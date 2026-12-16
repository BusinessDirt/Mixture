#include "mxpch.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"

#include <fstream>
#include <mutex>
#include <sstream>
#include <charconv>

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
            stream << "Type=" << static_cast<int>(metadata.Type) << "\n";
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

    bool AssetSerializer::TryLoadMetadata(const std::filesystem::path& assetPath, AssetMetadata& outMetadata)
    {
        auto metaPath = GetMetadataPath(assetPath);
        if (!std::filesystem::exists(metaPath)) return false;

        std::ifstream stream(metaPath);
        if (!stream.is_open()) return false;

        AssetMetadata parsed;
        bool foundGUID = false;
        bool foundType = false;
        std::string line;
        while (std::getline(stream, line))
        {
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
                    return false;
                parsed.ID = UUID(uuidValue);
                foundGUID = true;
            }
            else if (key == "Type")
            {
                unsigned int typeValue = 0;
                const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), typeValue);
                if (foundType || error != std::errc{} || end != value.data() + value.size()
                    || typeValue <= static_cast<unsigned int>(AssetType::None)
                    || typeValue >= static_cast<unsigned int>(AssetType::Count))
                    return false;
                parsed.Type = static_cast<AssetType>(typeValue);
                foundType = true;
            }
        }

        if (!foundGUID || !foundType || !stream.eof()) return false;
        parsed.FilePath = assetPath;
        outMetadata = std::move(parsed);
        return true;
    }

    bool AssetSerializer::ResolveMetadata(const std::filesystem::path& path, AssetType type, AssetMetadata& result)
    {
        // Cold requests for the same asset must agree on one ID before registration.
        std::lock_guard lock(MetadataSidecarMutex());
        if (HasMetadata(path))
        {
            AssetMetadata existing;
            if (!TryLoadMetadata(path, existing) || existing.Type != type) return false;
            result = std::move(existing);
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
