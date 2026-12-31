#pragma once

#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Mixture
{
	/** CPU-only browser index. One worker updates the index, the UI owns the returned rows. */
	class AssetBrowserModel
	{
	public:
		struct Row
		{
			std::filesystem::path Path;
			AssetMetadata Metadata;
			bool Folder = false;
			std::string Error;
			std::string SearchName;

			bool Matches(const std::filesystem::path& folder, std::string_view folded, AssetType type) const
			{
				const auto relative = Path.lexically_relative(folder);
				if (relative.empty() || relative == "." || *relative.begin() == "..")
					return false;
				if (folded.empty() && type == AssetType::None)
					return Path.parent_path() == folder;
				return (type == AssetType::None || Metadata.Type == type) && SearchName.find(folded) != std::string::npos;
			}
		};

		struct Changes
		{
			std::vector<Row> Updated;
			std::vector<std::filesystem::path> Removed;
			std::string Error;
		};

		static std::string Fold(std::string text)
		{
			for (auto& ch : text)
				ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
			return text;
		}

		/** Poll for changes without decoding any payload. Ignore symlinks and internal sidecars. */
		Changes Scan(const std::filesystem::path& root, const AssetRegistry& registry)
		{
			namespace fs = std::filesystem;
			Changes delta;
			++m_Generation;
			std::error_code error;
			for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error);
				 !error && it != fs::recursive_directory_iterator{}; it.increment(error))
			{
				const auto& file = it->path();
				if (file.extension() == ".meta" || file.extension() == ".tmp" || it->is_symlink(error))
					continue;
				const bool folder = it->is_directory(error);
				if (error || (!folder && !it->is_regular_file(error)))
					continue;
				const auto relative = file.lexically_relative(root);
				const auto type = folder ? AssetType::None : FolderType(relative);
				const auto logical = relative.lexically_relative(*relative.begin());
				const auto catalog = type == AssetType::None ? AssetMetadata{} : registry.FindByPath(type, logical);
				const auto sidecar = fs::path(file.string() + ".meta");
				std::error_code sidecarError;
				const bool hasSidecar = !folder && fs::is_regular_file(fs::symlink_status(sidecar, sidecarError));
				const auto stamp = hasSidecar ? fs::last_write_time(sidecar, sidecarError) : fs::file_time_type::min();
				auto& record = m_Files[relative];
				const bool changed = !record.Generation || record.Folder != folder || record.Stamp != stamp || record.Catalog != catalog.ID;
				record = {m_Generation, folder, stamp, catalog.ID};
				if (!changed)
					continue;
				Row row{relative, {}, folder, {}, Fold(relative.filename().string())};
				if (!folder)
				{
					row.Metadata.Type = type;
					row.Metadata.FilePath = logical;
					AssetMetadata disk;
					if (!hasSidecar)
						row.Error = "Unindexed file";
					else if (!AssetSerializer::TryLoadMetadata(file, disk) || disk.Type != type)
						row.Error = "Invalid sidecar or type folder";
					else if (catalog.ID.IsValid() && catalog.ID != disk.ID)
						row.Error = "Conflicting asset identity";
					else if (!catalog.ID.IsValid() && registry.Contains(disk.ID))
						row.Error = "Duplicate asset ID";
					else
						row.Metadata.ID = disk.ID;
				}
				delta.Updated.push_back(std::move(row));
			}
			if (error)
			{
				delta.Error = error.message();
				return delta;
			}
			std::erase_if(m_Files, [&](const auto& item)
						  {
                if (item.second.Generation == m_Generation)
                    return false;
                delta.Removed.push_back(item.first);
                return true; });
			return delta;
		}

	private:
		static AssetType FolderType(const std::filesystem::path& path)
		{
			for (uint8_t i = 1; i < static_cast<uint8_t>(AssetType::Count); ++i)
				if (*path.begin() == Utils::AssetTypeToString(static_cast<AssetType>(i)))
					return static_cast<AssetType>(i);
			return AssetType::None;
		}

		struct Record
		{
			uint64_t Generation = 0;
			bool Folder = false;
			std::filesystem::file_time_type Stamp{};
			UUID Catalog = 0;
		};

		uint64_t m_Generation = 0;
		std::map<std::filesystem::path, Record> m_Files;
	};
} // namespace Mixture
