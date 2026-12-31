#include "mxpch.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"

#include "Mixture/Util/FileStreamReader.hpp"

#include <charconv>
#include <expected>
#include <fstream>
#include <mutex>
#include <utility>

#if !defined(__cpp_lib_to_underlying) || __cpp_lib_to_underlying < 202102L
#error "Asset metadata requires a C++23 standard library with std::to_underlying"
#endif

namespace Mixture
{
	namespace
	{
		auto MetadataSidecarMutex() -> std::mutex&
		{
			static std::mutex mutex;
			return mutex;
		}

		auto WriteMetadataFile(const AssetMetadata& metadata) -> bool
		{
			auto metaPath = std::filesystem::path(metadata.FilePath.string() + ".meta");
			// Publish only a complete file. Keep the temporary on the same filesystem.
			auto temporary = metaPath;
			temporary += "." + std::to_string(static_cast<uint64_t>(UUID())) + ".tmp";
			std::ofstream stream(temporary, std::ios::out | std::ios::noreplace);
			if (!stream.is_open())
			{
				OPAL_ERROR("AssetManager", "Failed to write metadata file: {}", metaPath.string());
				return false;
			}

			stream << "GUID=" << static_cast<uint64_t>(metadata.ID) << "\n";
			stream << "Type=" << static_cast<unsigned>(std::to_underlying(metadata.Type)) << "\n";
			stream << "# Asset Type: " << Utils::AssetTypeToString(metadata.Type) << "\n";
			stream.close();
			std::error_code error;
			if (!stream.fail())
			{
				std::filesystem::rename(temporary, metaPath, error);
				if (!error)
					return true;
			}
			OPAL_ERROR("AssetManager", "Failed to publish metadata {}: {}", metaPath.string(),
					   error ? error.message() : "stream write failed");
			std::filesystem::remove(temporary, error);
			return false;
		}
	} // namespace

	auto AssetSerializer::GetMetadataPath(const std::filesystem::path& assetPath) -> std::filesystem::path
	{
		return assetPath.string() + ".meta";
	}

	auto AssetSerializer::HasMetadata(const std::filesystem::path& assetPath) -> bool
	{
		return std::filesystem::exists(GetMetadataPath(assetPath));
	}

	// Caller holds MetadataSidecarMutex for the entire read or read-create transaction.
	static auto DecodeMetadata(const std::filesystem::path& assetPath, const std::filesystem::path& sidecar) -> std::expected<AssetMetadata, std::errc>
	{
		FileStreamReader stream(sidecar);
		if (!stream.IsOpen())
			return std::unexpected(std::errc::io_error);
		AssetMetadata parsed;
		bool foundGUID = false;
		bool foundType = false;
		for (;;)
		{
			auto record = stream.ReadLine(4096);
			if (!record)
			{
				if (record.error() == std::errc::result_out_of_range)
					break;
				return std::unexpected(record.error());
			}
			const auto& line = *record;
			if (line.empty())
				continue;

			size_t delimiterPos = line.find('=');
			if (delimiterPos == std::string::npos)
				continue;

			std::string key = line.substr(0, delimiterPos);
			std::string value = line.substr(delimiterPos + 1);

			if (key == "GUID")
			{
				uint64_t uuidValue = 0;
				const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), uuidValue);
				if (foundGUID || error != std::errc{} || end != value.data() + value.size() || uuidValue == 0)
					return std::unexpected(std::errc::invalid_argument);
				parsed.ID = UUID(uuidValue);
				foundGUID = true;
			}
			else if (key == "Type")
			{
				unsigned int typeValue = 0;
				const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), typeValue);
				if (foundType || error != std::errc{} || end != value.data() + value.size() || typeValue <= std::to_underlying(AssetType::None) || typeValue >= std::to_underlying(AssetType::Count))
					return std::unexpected(std::errc::invalid_argument);
				parsed.Type = static_cast<AssetType>(typeValue);
				foundType = true;
			}
		}

		if (!foundGUID || !foundType)
			return std::unexpected(std::errc::invalid_argument);
		parsed.FilePath = assetPath;
		return parsed;
	}

	auto AssetSerializer::TryLoadMetadata(const std::filesystem::path& assetPath, AssetMetadata& outMetadata) -> bool
	{
		std::scoped_lock lock(MetadataSidecarMutex());
		auto parsed = DecodeMetadata(assetPath, GetMetadataPath(assetPath));
		if (!parsed)
			return false;
		outMetadata = std::move(*parsed);
		return true;
	}

	auto AssetSerializer::ResolveMetadata(const std::filesystem::path& path, AssetType type, AssetMetadata& result) -> bool
	{
		// Cold requests for the same asset must agree on one ID before registration.
		std::scoped_lock lock(MetadataSidecarMutex());
		if (HasMetadata(path))
		{
			auto existing = DecodeMetadata(path, GetMetadataPath(path));
			if (!existing || existing->Type != type)
				return false;
			result = std::move(*existing);
			return true;
		}
		if (!std::filesystem::is_regular_file(path))
			return false;
		AssetMetadata created{.ID = UUID(), .Type = type, .FilePath = path};
		if (!WriteMetadataFile(created))
			return false;
		result = std::move(created);
		return true;
	}

	auto AssetSerializer::WriteMetadata(const AssetMetadata& metadata) -> bool
	{
		std::scoped_lock lock(MetadataSidecarMutex());
		return WriteMetadataFile(metadata);
	}

	auto AssetSerializer::MovePair(const std::filesystem::path& root, const AssetMetadata& current,
								   const std::filesystem::path& destination) -> std::expected<void, std::string>
	{
		namespace fs = std::filesystem;
		std::scoped_lock lock(MetadataSidecarMutex());
		try
		{
			if (root.empty() || current.Type <= AssetType::None || current.Type >= AssetType::Count ||
				!current.ID.IsValid() || current.FilePath.empty())
				return std::unexpected("Invalid asset identity");
			const auto folder = root / Utils::AssetTypeToString(current.Type);
			const auto safe = [](const fs::path& base, const fs::path& relative)
			{
				if (relative.empty() || relative.has_root_path() || !relative.has_filename() || fs::is_symlink(base))
					return false;
				auto cursor = base;
				for (const auto& component : relative)
				{
					if (component == ".." || component == "." || component.has_root_path())
						return false;
					cursor /= component;
					if (fs::is_symlink(cursor))
						return false;
				}
				return true;
			};
			const auto target = destination.empty() ? root / ".Trash" : folder;
			const auto relative = destination.empty() ? fs::path(std::to_string(static_cast<uint64_t>(current.ID))) / current.FilePath.filename() : destination;
			if (!safe(folder, current.FilePath) || !safe(target, relative) || relative.extension() != current.FilePath.extension())
				return std::unexpected("Choose a relative path with the original extension and no links");
			const auto from = folder / current.FilePath;
			const auto to = target / relative;
			const auto oldSidecar = GetMetadataPath(from);
			const auto newSidecar = GetMetadataPath(to);
			if (!fs::is_regular_file(from) || !fs::is_regular_file(fs::symlink_status(oldSidecar)))
				return std::unexpected("Missing source asset or sidecar");
			const auto disk = DecodeMetadata(from, oldSidecar);
			if (!disk || disk->ID != current.ID || disk->Type != current.Type)
				return std::unexpected("Source identity changed. Refresh the catalog.");
			if (fs::exists(to) || fs::exists(fs::symlink_status(newSidecar)))
				return std::unexpected("Destination already exists");
			fs::create_directories(to.parent_path());
			fs::rename(from, to);
			std::error_code failure;
			fs::rename(oldSidecar, newSidecar, failure);
			if (failure)
			{
				std::error_code rollback;
				fs::rename(to, from, rollback);
				if (rollback)
					return std::unexpected("Restore payload from " + to.string() + " to " + from.string() + ": " + rollback.message());
				return std::unexpected("Sidecar move failed, payload restored: " + failure.message());
			}
			return {};
		}
		catch (const fs::filesystem_error& error)
		{
			return std::unexpected(error.what());
		}
	}
} // namespace Mixture
