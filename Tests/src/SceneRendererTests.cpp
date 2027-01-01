#include "Mixture/Assets/RuntimeAssets.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include "RuntimeFixtures.hpp"
#include <filesystem>
#include <fstream>
#include "Mixture/Render/RHI/MaterialTable.hpp"
#include <gtest/gtest.h>
#include "Mixture/Render/SceneRenderer.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"
#include "Mixture/Scene/Components.hpp"

namespace Mixture::Tests
{
	TEST(SceneRendererTests, LatestCameraLookDoesNotChangeSimulation)
	{
		Scene scene;
		auto camera = scene.CreateEntity();
		camera.AddComponent<CameraComponent>();
		scene.OnUpdate(1.0f / 60);
		auto& pose = camera.GetComponent<TransformComponent>();
		pose.Position.x = 8;
		pose.Rotation = glm::angleAxis(0.5f, glm::vec3(0, 1, 0));
		const auto sampled = scene.Freeze(0.25f);
		const auto current = SceneView::Extract(scene, 1);
		EXPECT_FLOAT_EQ(sampled.Camera.Position.x, 2);
		EXPECT_EQ(sampled.Camera.ViewProjection[0], current.Camera.ViewProjection[0]);
		EXPECT_FLOAT_EQ(pose.Position.x, 8);
	}

	TEST(SceneRendererTests, FrozenRevision)
	{
		Scene scene;
		auto entity = scene.CreateEntity();
		entity.AddComponent<MeshRendererComponent>();
		auto view = SceneView::Extract(scene, 1);
		scene.DestroyEntity(entity);
		ASSERT_EQ(view.Draws.size(), 1u);
		EXPECT_EQ(view.Draws.front().Bindings.Texture, Material::DefaultTexture());
	}

	TEST(SceneRendererTests, Teleport)
	{
		Scene scene;
		auto entity = scene.CreateEntity();
		entity.AddComponent<MeshRendererComponent>();
		auto& world = scene.GetFlecsWorld();
		world.system<TransformComponent>().each([](TransformComponent& t)
												{ t.Position.x += 2; });
		scene.OnUpdate(1.0f / 60);
		const auto frozen = scene.Freeze(0.5f);
		ASSERT_EQ(frozen.Draws.size(), 1u);
		EXPECT_FLOAT_EQ(frozen.Draws.front().Model[3].x, 1);
		scene.Teleport(entity, TransformComponent(glm::vec3(42)));
		EXPECT_FLOAT_EQ(scene.Freeze(0).Draws.at(0).Model[3].x, 42);
		EXPECT_FLOAT_EQ(frozen.Draws.front().Model[3].x, 1);
	}

	TEST(SceneRendererTests, SnapshotSurvivesSceneEditsAndSkipsDisabledMeshes)
	{
		Scene scene;
		auto visible = scene.CreateEntity("Shown");
		visible.AddComponent<MeshRendererComponent>();
		auto hidden = scene.CreateEntity("Hidden");
		hidden.AddComponent<MeshRendererComponent>();
		hidden.GetComponent<MeshRendererComponent>().Enabled = false;
		const auto snapshot = SceneView::Extract(scene, 1.0f);
		ASSERT_EQ(snapshot.Draws.size(), 1u);
		auto surface = visible.GetComponent<MeshRendererComponent>().MaterialAsset;
		scene.DestroyEntity(visible);
		EXPECT_TRUE(SceneView::Extract(scene, 1.0f).Draws.empty());
		const float initial = surface->GetRoughness();
		surface->SetRoughness(0.9f);
		EXPECT_FLOAT_EQ(snapshot.Draws.front().Surface.Roughness, initial);
		hidden.GetComponent<MeshRendererComponent>().Enabled = true;
		EXPECT_EQ(SceneView::Extract(scene, 1.0f).Draws.size(), 1u);
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(SceneRendererTests, FrozenTextureSurvivesReload)
	{
		struct Image final : RHI::ITexture
		{
			uint32_t GetWidth() const override
			{
				return 1;
			}

			uint32_t GetHeight() const override
			{
				return 1;
			}

			RHI::Format GetFormat() const override
			{
				return RHI::Format::R8G8B8A8_UNORM;
			}

			std::string_view GetDebugName() const override
			{
				return "Albedo";
			}
		};

		struct Fixture
		{
			AssetManager& Manager = AssetManager::Get();
			std::filesystem::path Root = std::filesystem::temp_directory_path() / std::to_string(uint64_t(UUID()));

			~Fixture()
			{
				Manager.Shutdown();
				std::filesystem::remove_all(Root);
			}
		} fixture;

		auto& assets = fixture.Manager;
		assets.Init();
		assets.SetGraphicsAPI(RHI::GraphicsAPI::Vulkan);
		const auto shader = fixture.Root / "Shader/test.slang";
		const auto material = fixture.Root / "Material/surface";
		const auto texture = fixture.Root / "Texture/image.ppm";
		for (const auto& path : {shader, material, texture})
			std::filesystem::create_directories(path.parent_path());
		std::ofstream(shader) << R"(struct Data { float4 color; float metallic; float roughness; float2 tiling; };
            [[vk::binding(0, 1)]] ConstantBuffer<Data> u_Material;
            [shader("fragment")] float4 main() : SV_Target { return float4(u_Material.roughness); })";
		std::ofstream(material) << RuntimeFixtures::Surface;
		std::ofstream(texture, std::ios::binary) << "P6\n1 1\n255\nabc";
		ASSERT_TRUE(AssetSerializer::WriteMetadata({101, AssetType::Shader, shader}));
		ASSERT_TRUE(AssetSerializer::WriteMetadata({102, AssetType::Texture, texture}));
		ASSERT_TRUE(AssetSerializer::WriteMetadata({103, AssetType::Material, material}));
		assets.SetAssetRoot(fixture.Root);
		assets.SetUploader(AssetType::Texture, [](const Ref<IAsset>& asset)
						   {
            std::static_pointer_cast<TextureAsset>(asset)->Texture = CreateRef<Image>();
            return [] {}; });
		auto demand = assets.RequestAsset(103);
		assets.WaitForIdle();
		auto surface = assets.GetResource<Material>(assets.GetAsset(AssetType::Material, "surface"));
		ASSERT_TRUE(surface);
		Scene scene;
		auto entity = scene.CreateEntity();
		entity.AddComponent<MeshRendererComponent>();
		entity.GetComponent<MeshRendererComponent>().MaterialAsset = surface;
		const auto old = SceneView::Extract(scene, 1);
		auto original = surface->Bindings().Texture->Texture;
		ASSERT_TRUE(original);
		ASSERT_TRUE(assets.ReloadAsset(102));
		assets.WaitForIdle();
		const auto current = SceneView::Extract(scene, 1);
		EXPECT_NE(original, surface->Bindings().Texture->Texture);
		EXPECT_EQ(old.Draws.at(0).AlbedoMaps.Selected(), original.get());
		EXPECT_EQ(current.Draws.at(0).AlbedoMaps.Selected(), surface->Bindings().Texture->Texture.get());
	}

	TEST(SceneRendererTests, PinnedMaterial)
	{
		struct Image final : RHI::ITexture
		{
			uint32_t GetWidth() const override
			{
				return 1;
			}

			uint32_t GetHeight() const override
			{
				return 1;
			}

			RHI::Format GetFormat() const override
			{
				return RHI::Format::R8G8B8A8_UNORM;
			}

			std::string_view GetDebugName() const override
			{
				return "Albedo";
			}
		};

		RHI::MaterialTable table(1);
		auto original = CreateRef<Image>();
		auto replacement = CreateRef<Image>();
		auto indirect = CreateRef<Image>();
		std::weak_ptr<Image> retained = indirect;
		auto first = table.Publish({indirect, original}, 1);
		auto recorded = table.Pin(first);
		EXPECT_EQ(recorded.Mode(true), RHI::MaterialMode::Indexed);
		EXPECT_EQ(recorded.Mode(false), RHI::MaterialMode::Conventional);
		auto next = table.Replace(first, {replacement}, 0);
		EXPECT_NE(next.Slot, first.Slot);
		EXPECT_THROW(table.Pin(first), std::invalid_argument);
		EXPECT_EQ(recorded.Selected(), original.get());
		EXPECT_EQ(recorded.Select(0).Selected(), indirect.get());
		EXPECT_EQ(recorded.Select(0).Retain(), recorded.Retain());
		EXPECT_THROW(recorded.Select(2), std::invalid_argument);
		EXPECT_EQ(table.Pin(next).Selected(), replacement.get());
		EXPECT_EQ(table.Pin(next).Mode(true), RHI::MaterialMode::Conventional);
		indirect.reset();
		EXPECT_FALSE(retained.expired());
		EXPECT_THROW(table.Replace(next, {replacement}, 1), std::invalid_argument);
		EXPECT_EQ(table.Pin(next).Selected(), replacement.get());
		recorded = {};
		EXPECT_TRUE(retained.expired());
		auto recycled = table.Replace(next, {original}, 0);
		EXPECT_EQ(recycled.Slot, first.Slot);
		EXPECT_NE(recycled.Generation, first.Generation);
		EXPECT_THROW(table.Pin(first), std::invalid_argument);
		EXPECT_EQ(table.Pin(recycled).Mode(true), RHI::MaterialMode::Indexed);
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(SceneRendererTests, MissingMeshDoesNotDrawProceduralGeometry)
	{
		Scene scene;
		auto entity = scene.CreateEntity();
		entity.AddComponent<MeshRendererComponent>();
		entity.GetComponent<MeshRendererComponent>().MeshPath = "unavailable.glb";
		EXPECT_TRUE(SceneView::Extract(scene, 1).Draws.empty());
		entity.GetComponent<MeshRendererComponent>().MeshPath.clear();
		EXPECT_EQ(SceneView::Extract(scene, 1).Draws.size(), 1u);
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(SceneRendererTests, ImportedGeometrySurvivesSceneAndManager)
	{
		struct Buffer final : RHI::IBuffer
		{
			explicit Buffer(RHI::BufferUsage usage) : Usage(usage) {}

			RHI::BufferUsage GetUsage() const override
			{
				return Usage;
			}

			uint64_t GetSize() const override
			{
				return Usage == RHI::BufferUsage::Index ? 12 : 96;
			}

			RHI::BufferUsage Usage;
		};

		SceneView frozen;
		{
			struct Fixture
			{
				AssetManager& Manager = AssetManager::Get();
				std::filesystem::path Root = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));

				~Fixture()
				{
					Manager.Shutdown();
					std::filesystem::remove_all(Root);
				}
			} fixture;

			auto& assets = fixture.Manager;
			assets.Init();
			const auto path = fixture.Root / "Mesh/triangle.glb";
			std::filesystem::create_directories(path.parent_path());
			std::filesystem::copy_file("Tests/Fixtures/Playable/triangle.glb", path);
			ASSERT_TRUE(AssetSerializer::WriteMetadata({71, AssetType::Mesh, path}));
			assets.SetAssetRoot(fixture.Root);
			assets.SetUploader(AssetType::Mesh, [](const Ref<IAsset>& candidate)
							   {
                auto mesh = std::static_pointer_cast<MeshAsset>(candidate);
                mesh->VertexBuffer = CreateRef<Buffer>(RHI::BufferUsage::Vertex);
                mesh->IndexBuffer = CreateRef<Buffer>(RHI::BufferUsage::Index);
                return []{}; });
			auto ticket = assets.RequestAsset(71);
			assets.WaitForIdle();
			ASSERT_EQ(ticket.Status(), ResidencyStatus::Published);
			Scene scene;
			auto entity = scene.CreateEntity();
			entity.AddComponent<MeshRendererComponent>();
			entity.GetComponent<MeshRendererComponent>().MeshPath = "triangle.glb";
			frozen = SceneView::Extract(scene, 1);
		}
		ASSERT_EQ(frozen.Draws.size(), 1u);
		EXPECT_EQ(frozen.Draws.front().IndexCount, 3u);
		ASSERT_TRUE(frozen.Draws.front().Vertices);
		ASSERT_TRUE(frozen.Draws.front().Indices);
		EXPECT_EQ(frozen.Draws.front().Indices->GetUsage(), RHI::BufferUsage::Index);
	}
} // namespace Mixture::Tests
