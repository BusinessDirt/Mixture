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
        std::mutex& MetadataSidecarMutex()
        {
            static std::mutex mutex;
            return mutex;
        }

        bool WriteMetadataFile(const AssetMetadata& metadata)
        {
            auto metaPath = std::filesystem::path(metadata.FilePath.string() + ".meta");
            std::ofstream stream(metaPath);
            if (!stream.is_open())
            {
                OPAL_ERROR("AssetManager", "Failed to write metadata file: {}", metaPath.string());
                return false;
            }

            stream << "GUID=" << static_cast<uint64_t>(metadata.ID) << "\n";
            stream << "Type=" << static_cast<unsigned>(std::to_underlying(metadata.Type)) << "\n";
            stream << "# Asset Type: " << Utils::AssetTypeToString(metadata.Type) << "\n";
            stream.close();
            return !stream.fail();
        }
    }
    std::filesystem::path AssetSerializer::GetMetadataPath(const std::filesystem::path& assetPath)
    {
        return assetPath.string() + ".meta";
    }

    bool AssetSerializer::HasMetadata(const std::filesystem::path& assetPath)
    {
        return std::filesystem::exists(GetMetadataPath(assetPath));
    }

    // Caller holds MetadataSidecarMutex for the entire read or read-create transaction.
    static std::expected<AssetMetadata, std::errc> DecodeMetadata(const std::filesystem::path& assetPath, const std::filesystem::path& sidecar)
    {
        FileStreamReader stream(sidecar);
        if (!stream.IsOpen()) return std::unexpected(std::errc::io_error);
        AssetMetadata parsed;
        bool foundGUID = false;
        bool foundType = false;
        for (;;)
        {
            auto record = stream.ReadLine(4096);
            if (!record)
            {
                if (record.error() == std::errc::result_out_of_range) break;
                return std::unexpected(record.error());
            }
            const auto& line = *record;
            if (line.empty()) continue;

            size_t delimiterPos = line.find('=');
            if (delimiterPos == std::string::npos) continue;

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
                if (foundType || error != std::errc{} || end != value.data() + value.size()
                    || typeValue <= std::to_underlying(AssetType::None)
                    || typeValue >= std::to_underlying(AssetType::Count))
                    return std::unexpected(std::errc::invalid_argument);
                parsed.Type = static_cast<AssetType>(typeValue);
                foundType = true;
            }
        }

        if (!foundGUID || !foundType) return std::unexpected(std::errc::invalid_argument);
        parsed.FilePath = assetPath;
        return parsed;
    }

    bool AssetSerializer::TryLoadMetadata(const std::filesystem::path& assetPath, AssetMetadata& outMetadata)
    {
        std::lock_guard lock(MetadataSidecarMutex());
        auto parsed = DecodeMetadata(assetPath, GetMetadataPath(assetPath));
        if (!parsed) return false;
        outMetadata = std::move(*parsed);
        return true;
    }

    bool AssetSerializer::ResolveMetadata(const std::filesystem::path& path, AssetType type, AssetMetadata& result)
    {
        // Cold requests for the same asset must agree on one ID before registration.
        std::lock_guard lock(MetadataSidecarMutex());
        if (HasMetadata(path))
        {
            auto existing = DecodeMetadata(path, GetMetadataPath(path));
            if (!existing || existing->Type != type) return false;
            result = std::move(*existing);
            return true;
        }
        if (!std::filesystem::is_regular_file(path)) return false;
        AssetMetadata created{ UUID(), type, path };
        if (!WriteMetadataFile(created)) return false;
        result = std::move(created);
        return true;
    }

    bool AssetSerializer::WriteMetadata(const AssetMetadata& metadata)
    {
        std::lock_guard lock(MetadataSidecarMutex());
        return WriteMetadataFile(metadata);
    }
}
