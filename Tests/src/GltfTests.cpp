#include "Mixture/Assets/GltfImporter.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "RuntimeFixtures.hpp"
#include <algorithm>
#include <fstream>
#include <array>
#include <span>
#include <string>
#include <utility>
#include <iterator>
#include <gtest/gtest.h>

namespace Mixture
{
	namespace
	{
		auto ReadTriangle() -> Vector<char>
		{
			std::ifstream input("Tests/Fixtures/Playable/triangle.glb", std::ios::binary);
			return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
		}
	} // namespace

	TEST(GltfTests, MatchesLegacyTriangle)
	{
		const auto bytes = ReadTriangle();
		ASSERT_FALSE(bytes.empty());
		RuntimeAssetSerializer serializer;
		const AssetMetadata metadata{.ID = 71, .Type = AssetType::Mesh, .FilePath = "triangle.glb"};
		auto mesh = std::dynamic_pointer_cast<MeshAsset>(serializer.Load(bytes, metadata));
		ASSERT_TRUE(mesh);
		auto legacy = std::dynamic_pointer_cast<MeshAsset>(serializer.Load(RuntimeFixtures::FixtureBytes(RuntimeFixtures::Triangle), {.ID = 71, .Type = AssetType::Mesh, .FilePath = "triangle"}));
		ASSERT_TRUE(legacy);
		EXPECT_EQ(mesh->GetID(), UUID(71));
		EXPECT_EQ(mesh->Indices, legacy->Indices);
		for (size_t i = 0; i < 3; ++i)
		{
			EXPECT_EQ(mesh->Vertices[i].Position, legacy->Vertices[i].Position);
			EXPECT_EQ(mesh->Vertices[i].Normal, legacy->Vertices[i].Normal);
			EXPECT_EQ(mesh->Vertices[i].UV, legacy->Vertices[i].UV);
		}
	}

	TEST(GltfTests, PreservesVariableGeometry)
	{
		// Interleave four vertices, then reference the fourth from a second face.
		std::string json = R"({"asset":{"version":"2.0"},"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3}]}],
        "buffers":[{"byteLength":140}],"bufferViews":[{"buffer":0,"byteLength":128,"byteStride":32},{"buffer":0,"byteOffset":128,"byteLength":12}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
        {"bufferView":0,"byteOffset":12,"componentType":5126,"count":4,"type":"VEC3"},
        {"bufferView":0,"byteOffset":24,"componentType":5126,"count":4,"type":"VEC2"},
        {"bufferView":1,"componentType":5123,"count":6,"type":"SCALAR"}]})";
		json.resize(4096, ' ');
		Vector<char> data;
		const auto append = [&](const auto& array)
		{
			const auto raw = std::as_bytes(std::span(array));
			const auto* start = reinterpret_cast<const char*>(raw.data());
			data.insert(data.end(), start, start + raw.size());
		};
		append(std::array<uint32_t, 5>{0x46546c67, 2, 4264, 4096, 0x4e4f534a});
		append(json);
		append(std::array<uint32_t, 2>{140, 0x004e4942});
		append(std::array<float, 32>{0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, 0, 1, 1, 1, 0, 1, 0, 0, 0, 1, 0, 1});
		append(std::array<uint16_t, 6>{0, 1, 2, 2, 3, 0});
		RuntimeAssetSerializer serializer;
		auto mesh = std::dynamic_pointer_cast<MeshAsset>(serializer.Load(data, {71, AssetType::Mesh, "quad.glb"}));
		ASSERT_TRUE(mesh);
		ASSERT_EQ(mesh->VertexData().size(), 4u);
		ASSERT_EQ(mesh->IndexData().size(), 6u);
		EXPECT_EQ(mesh->IndexData()[4], 3u);
		EXPECT_FLOAT_EQ(mesh->VertexData()[3].UV[1], 1.f);
	}

	TEST(GltfTests, RejectsInvalidInput)
	{
		auto bytes = ReadTriangle();
		ASSERT_GT(bytes.size(), 104u);
		RuntimeAssetSerializer serializer;
		const AssetMetadata metadata{.ID = 71, .Type = AssetType::Mesh, .FilePath = "triangle.glb"};
		for (const auto& [field, replacement] : std::initializer_list<std::pair<std::string, std::string>>{
				 {"\"byteOffset\":96", "99"}, {"\"count\":3", "9"}, {"\"NORMAL\"", "BADBAD\""}, {"\"componentType\":5123", "5126"}, {R"("version":"2.0")", "1.0\""}})
		{
			auto broken = bytes;
			const auto it = std::ranges::search(broken, field).begin();
			ASSERT_NE(it, broken.end());
			std::ranges::copy(replacement, it + (field.size() - replacement.size()));
			EXPECT_FALSE(serializer.Load(broken, metadata)) << field;
		}
		bytes[bytes.size() - 4] = 3;
		EXPECT_FALSE(serializer.Load(bytes, metadata));
		bytes.resize(12);
		EXPECT_FALSE(serializer.Load(bytes, metadata));
	}
} // namespace Mixture

namespace Mixture
{
	TEST(GltfTests, ImportProtectsExistingPayloadAndIdentity)
	{
		namespace fs = std::filesystem;
		const auto root = fs::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));
		const auto source = root / "triangle.glb";
		fs::create_directories(root);
		fs::copy_file("Tests/Fixtures/Playable/triangle.glb", source);
		auto imported = ImportMeshFile(source, root);
		ASSERT_TRUE(imported) << imported.error();
		EXPECT_EQ(imported->FilePath, "triangle.glb");
		const auto destination = root / "Mesh/triangle.glb";
		EXPECT_FALSE(ImportMeshFile(source, root));
		const auto reimport = ImportMeshFile(destination, root);
		ASSERT_TRUE(reimport);
		EXPECT_EQ(reimport->ID, imported->ID);
		std::ofstream(root / "broken.glb") << "bad data";
		EXPECT_FALSE(ImportMeshFile(root / "broken.glb", root));
		EXPECT_FALSE(fs::exists(root / "Mesh/broken.glb"));
		EXPECT_FALSE(fs::exists(root / "Mesh/broken.glb.meta"));
		EXPECT_EQ(fs::file_size(destination), fs::file_size(source));
		fs::remove_all(root);
	}
} // namespace Mixture
