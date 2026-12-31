#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"
#include <cstring>
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "RuntimeFixtures.hpp"
#include <gtest/gtest.h>
#include <fstream>
#include <iterator>
#include <limits>

namespace Mixture::Tests
{
	TEST(MaterialDocumentTests, NamedFieldsRoundTripAndFailedSaveRetainsFile)
	{
		RuntimeAssetSerializer serializer;
		const AssetMetadata metadata{72, AssetType::Material, "surface"};
		const auto bytes = RuntimeFixtures::FixtureBytes("Material 2 Shader 101 Texture albedo 102 Parameters 3 roughness float 0.375 tiling float2 2 4 metallic float 0.25");
		const auto surface = std::dynamic_pointer_cast<RuntimeMaterial>(serializer.Load(bytes, metadata));
		ASSERT_TRUE(surface);
		EXPECT_EQ(surface->GetTiling(), glm::vec2(2, 4));
		EXPECT_FLOAT_EQ(surface->GetMetallic(), 0.25f);
		const auto path = std::filesystem::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));
		serializer.Save(path, surface);
		surface->SetRoughness(std::numeric_limits<float>::infinity());
		EXPECT_THROW(serializer.Save(path, surface), std::invalid_argument);
		std::ifstream input(path);
		const auto restored = std::dynamic_pointer_cast<RuntimeMaterial>(serializer.Load(Vector<char>(std::istreambuf_iterator<char>(input), {}), metadata));
		input.close();
		std::filesystem::remove(path);
		ASSERT_TRUE(restored);
		EXPECT_EQ(restored->Dependencies[0].ID, UUID(101));
		EXPECT_EQ(restored->Dependencies[1].ID, UUID(102));
		EXPECT_FLOAT_EQ(restored->GetRoughness(), 0.375f);
		EXPECT_EQ(restored->GetTiling(), glm::vec2(2, 4));
	}

	TEST(MaterialDocumentTests, RejectsInvalidFields)
	{
		RuntimeAssetSerializer serializer;
		for (const auto* suffix : {"1 unknown float 1", "1 roughness uint 2", "1 tiling float2 1", "2 roughness float 1 roughness float 0", "1 metallic float nan", "7", "1 albedoColor float3 1 2 3"})
		{
			const auto data = RuntimeFixtures::FixtureBytes(std::string("Material 2 Shader 101 Texture albedo 102 Parameters ") + suffix);
			EXPECT_FALSE(serializer.Load(data, {72, AssetType::Material, "surface"})) << suffix;
		}
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(MaterialDocumentTests, PacksCompatibleFieldsByNameAcrossReload)
	{
		ShaderReflectionData reflection;
		reflection.UniformBuffers.push_back({"u_Material", ShaderReflectionData::ResourceType::UniformBuffer, 1, 0, 32, 1});
		reflection.SurfaceMembers = {{"roughness", 20, 1}, {"metallic", 16, 1}};
		MaterialData surface;
		surface.Roughness = 0.625f;
		surface.Metallic = 0.25f;
		constexpr auto fields = (1u << 3) | (1u << 4);
		auto before = PackSurface(surface, fields, reflection);
		ASSERT_TRUE(before);
		std::swap(reflection.SurfaceMembers[0].Offset, reflection.SurfaceMembers[1].Offset);
		auto after = PackSurface(surface, fields, reflection);
		ASSERT_TRUE(after);
		float value = 0;
		std::memcpy(&value, after->data() + 16, sizeof(value));
		EXPECT_FLOAT_EQ(value, 0.625f);
		EXPECT_NE(*before, *after);
		reflection.SurfaceMembers[0].FloatCount = 2;
		EXPECT_FALSE(PackSurface(surface, fields, reflection));
		reflection.SurfaceMembers[0].FloatCount = 1;
		reflection.SurfaceMembers[0].Offset = 32;
		EXPECT_FALSE(PackSurface(surface, fields, reflection));
		reflection.SurfaceMembers.clear();
		EXPECT_FALSE(PackSurface(surface, fields, reflection));
	}
} // namespace Mixture::Tests

namespace Mixture::Tests
{
	TEST(MaterialDocumentTests, CompiledDefaultSurfaceSupportsAuthoredProperties)
	{
		std::ifstream shader("Assets/Shader/Default.slang");
		ASSERT_TRUE(shader);
		const std::string source(std::istreambuf_iterator<char>(shader), {});
		for (int variant = 0; variant < 3; ++variant)
		{
			const auto result = ShaderCompiler::CompileDetailed("#define MX_MATERIAL_MODE " + std::to_string(variant) + "\n" + source, RHI::GraphicsAPI::Vulkan);
			ASSERT_TRUE(result.Succeeded()) << result.Diagnostics;
			const auto packed = PackSurface(MaterialData{}, (1u << SurfaceFields.size()) - 1, result.Reflection);
			ASSERT_TRUE(packed) << packed.error();
		}
	}
} // namespace Mixture::Tests
