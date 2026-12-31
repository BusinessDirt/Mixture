#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>

namespace Mixture
{
	TEST(AssetDiscoveryTests, OnlyIndexesTypedPayloadsWithMatchingSidecars)
	{
		namespace fs = std::filesystem;
		const auto root = fs::temp_directory_path() / ("MixtureCatalog-" + std::to_string(static_cast<uint64_t>(UUID())));
		const auto folder = root / "Mesh" / "nested";
		fs::create_directories(folder);
		const auto add = [&](const char* name, UUID id, AssetType type, bool payload)
			-> void
		{
			const auto file = folder / name;
			if (payload)
				std::ofstream(file) << "intentionally undecodable";
			EXPECT_TRUE(AssetSerializer::WriteMetadata({id, type, file}));
		};
		add("triangle.glb", 71, AssetType::Mesh, true);
		add("missing.glb", 72, AssetType::Mesh, false);
		add("misplaced", 73, AssetType::Material, true);
		std::ofstream(folder / "unknown.glb") << "no sidecar";

		AssetRegistry registry;
		registry.IndexSidecars(root);
		registry.IndexSidecars(root);
		EXPECT_EQ(registry.GetAssets().size(), 1u);
		EXPECT_EQ(registry.FindByPath(AssetType::Mesh, "nested/triangle.glb").ID, UUID(71));
		EXPECT_FALSE(fs::exists(folder / "unknown.glb.meta"));
		fs::remove_all(root);
	}
} // namespace Mixture
