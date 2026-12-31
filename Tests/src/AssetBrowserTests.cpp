#include "../../Editor/include/AssetBrowserModel.hpp"
#include <fstream>
#include <gtest/gtest.h>

namespace Mixture::Tests
{
	TEST(AssetBrowserTests, FiltersAndReconcilesSidecarsWithoutPayloadDecoding)
	{
		namespace fs = std::filesystem;
		const auto root = fs::temp_directory_path() / std::to_string(static_cast<uint64_t>(UUID()));
		const auto mesh = root / "Mesh/nested/Triangle.glb";
		fs::create_directories(mesh.parent_path());
		std::ofstream(mesh) << "undecodable";
		ASSERT_TRUE(AssetSerializer::WriteMetadata({71, AssetType::Mesh, mesh}));
		AssetRegistry registry;
		registry.IndexSidecars(root);
		AssetBrowserModel model;
		auto initial = model.Scan(root, registry);
		ASSERT_EQ(initial.Updated.size(), 3u);
		const auto& row = initial.Updated.back();
		EXPECT_EQ(row.Metadata.ID, UUID(71));
		EXPECT_TRUE(row.Matches({}, AssetBrowserModel::Fold("TRI"), AssetType::Mesh));
		EXPECT_FALSE(row.Matches({}, "tri", AssetType::Texture));
		EXPECT_TRUE(model.Scan(root, registry).Updated.empty());
		fs::remove(mesh.string() + ".meta");
		auto missing = model.Scan(root, registry);
		ASSERT_EQ(missing.Updated.size(), 1u);
		EXPECT_FALSE(missing.Updated.front().Error.empty());
		fs::remove(mesh);
		auto removed = model.Scan(root, registry);
		EXPECT_EQ(removed.Removed.size(), 1u);
		fs::remove_all(root);
	}
} // namespace Mixture::Tests
