#include "mxpch.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"

namespace Mixture
{
    void AssetRegistry::IndexSidecars(const std::filesystem::path& root)
    {
        namespace fs = std::filesystem;
        for (uint8_t value = 1; value < static_cast<uint8_t>(AssetType::Count); ++value)
        {
            const auto type = static_cast<AssetType>(value);
            const auto folder = root / Utils::AssetTypeToString(type);
            std::error_code error;
            if (!fs::is_directory(fs::symlink_status(folder, error)))
                continue;
            fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, error);
            for (; !error && it != fs::recursive_directory_iterator{}; it.increment(error))
            {
                auto path = it->path();
                std::error_code status;
                if (path.extension() != ".meta" || !fs::is_regular_file(it->symlink_status(status)))
                    continue;
                path.replace_extension();
                AssetMetadata metadata;
                if (!fs::is_regular_file(fs::symlink_status(path, status)) ||
                    !AssetSerializer::TryLoadMetadata(path, metadata) || metadata.Type != type)
                    continue;
                metadata.FilePath = path.lexically_relative(folder);
                if (!RegisterAsset(metadata))
                    OPAL_WARN("AssetManager", "Conflicting catalog entry: {}", path.string());
            }
            if (error)
                OPAL_WARN("AssetManager", "Catalog scan failed: {}", error.message());
        }
    }

	auto AssetRegistry::NormalizePath(const std::filesystem::path& path) -> std::string
	{
		std::string normalized = path.lexically_normal().generic_string();
#ifdef _WIN32
		std::transform(normalized.begin(), normalized.end(), normalized.begin(),
					   [](unsigned char character)
					   { return static_cast<char>(std::tolower(character)); });
#endif
		return normalized;
	}

	auto AssetRegistry::RegisterAsset(const AssetMetadata& metadata) -> bool
	{
		if (metadata.ID.IsValid() && metadata.Type > AssetType::None && metadata.Type < AssetType::Count)
		{
			std::unique_lock lock(m_Mutex);
			if (auto existing = m_Assets.find(metadata.ID); existing != m_Assets.end())
			{
				if (existing->second.Type != metadata.Type || NormalizePath(existing->second.FilePath) != NormalizePath(metadata.FilePath))
				{
					OPAL_ERROR("AssetManager", "Conflicting metadata for asset GUID {}", static_cast<uint64_t>(metadata.ID));
					return false;
				}
				return true;
			}

			auto& pathIndex = m_PathIndex[static_cast<size_t>(metadata.Type)];
			const std::string normalizedPath = NormalizePath(metadata.FilePath);
			if (const auto existingPath = pathIndex.find(normalizedPath);
				existingPath != pathIndex.end() && existingPath->second != metadata.ID)
			{
				OPAL_ERROR("AssetManager", "Asset path '{}' already belongs to a different GUID", metadata.FilePath.string());
				return false;
			}

			m_Assets[metadata.ID] = metadata;
			pathIndex[normalizedPath] = metadata.ID;
			return true;
		}

		OPAL_WARN("AssetManager", "Attempted to register invalid asset metadata: {0}", metadata.FilePath.string());
		return false;
	}

	void AssetRegistry::UnregisterAsset(UUID id)
	{
		std::unique_lock lock(m_Mutex);
		if (auto it = m_Assets.find(id); it != m_Assets.end())
		{
			auto& index = m_PathIndex[static_cast<size_t>(it->second.Type)];
			const auto pathIt = index.find(NormalizePath(it->second.FilePath));
			if (pathIt != index.end() && pathIt->second == id)
				index.erase(pathIt);
			m_Assets.erase(it);
		}
	}

	auto AssetRegistry::Contains(UUID id) const -> bool
	{
		std::shared_lock lock(m_Mutex);
		return m_Assets.find(id) != m_Assets.end();
	}

	bool AssetRegistry::Matches(UUID id, AssetType expected) const
    {
        const auto metadata = GetMetadata(id);
        return metadata.ID.IsValid() && metadata.Type == expected;
    }

    auto AssetRegistry::GetMetadata(UUID id) const -> AssetMetadata
	{
		std::shared_lock lock(m_Mutex);
		auto it = m_Assets.find(id);
		if (it != m_Assets.end())
		{
			return it->second;
		}
		return {};
	}

	auto AssetRegistry::FindByPath(AssetType type, const std::filesystem::path& path) const -> AssetMetadata
	{
		if (type <= AssetType::None || type >= AssetType::Count)
			return {};

		std::shared_lock lock(m_Mutex);
		const auto& index = m_PathIndex[static_cast<size_t>(type)];
		const auto pathIt = index.find(NormalizePath(path));
		if (pathIt == index.end())
			return {};
		const auto assetIt = m_Assets.find(pathIt->second);
		return assetIt != m_Assets.end() ? assetIt->second : AssetMetadata{};
	}

	auto AssetRegistry::GetPath(UUID id) const -> std::filesystem::path
	{
		std::shared_lock lock(m_Mutex);
		auto it = m_Assets.find(id);
		if (it != m_Assets.end())
		{
			return it->second.FilePath;
		}
		return {};
	}

	auto AssetRegistry::GetAssets() const -> std::unordered_map<UUID, AssetMetadata>
	{
		std::shared_lock lock(m_Mutex);
		return m_Assets;
	}

	void AssetRegistry::AddRedirector(AssetType type, const std::filesystem::path& oldPath, const std::filesystem::path& newPath)
	{
		std::unique_lock lock(m_Mutex);
		// Store using generic_string to ensure consistency across platforms
		m_Redirectors[type][oldPath.generic_string()] = newPath.generic_string();
	}

	auto AssetRegistry::ResolvePath(AssetType type, const std::filesystem::path& path) const -> std::filesystem::path
	{
		std::shared_lock lock(m_Mutex);
		auto typeIt = m_Redirectors.find(type);
		if (typeIt == m_Redirectors.end())
		{
			return path;
		}

		const auto& redirectMap = typeIt->second;
		std::string currentPathStr = path.generic_string();
		bool redirected = false;

		// Follow redirection chain (max depth 10 to prevent infinite loops)
		for (int i = 0; i < 10; ++i)
		{
			auto it = redirectMap.find(currentPathStr);
			if (it == redirectMap.end())
			{
				if (redirected)
				{
					OPAL_LOG_DEBUG("AssetManager", "Asset path redirected: '{}' -> '{}'", path.string(), currentPathStr);
				}

				return {currentPathStr};
			}
			// Found a redirect, update current path and continue
			currentPathStr = it->second;
			redirected = true;
		}

		OPAL_ERROR("AssetManager", "Redirector loop detected for asset path: {}", path.string());
		return {currentPathStr};
	}

	void AssetRegistry::Clear()
	{
		std::unique_lock lock(m_Mutex);
		m_Assets.clear();
		for (auto& index : m_PathIndex)
			index.clear();
		m_Redirectors.clear();
	}
} // namespace Mixture
