#include "mxpch.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"

#include "Mixture/Assets/Shaders/ShaderSerializer.hpp"
#include "Mixture/Assets/Textures/TextureSerializer.hpp"

#include <fstream>
#include <limits>

namespace Mixture
{
    void AssetManager::Init(Scope<IAssetExecutor> executor)
    {
        std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
        if (m_Initialized)
        {
            OPAL_LOG_DEBUG("AssetManager", "Init ignored because the service is already running.");
            return;
        }

        m_Serializers[AssetType::Shader] = CreateScope<ShaderSerializer>();
        m_Serializers[AssetType::Texture] = CreateScope<TextureSerializer>();

        m_AssetCache.SetEvictionCallback([](const UUID& id, const Ref<IAsset>& asset)
        {
            OPAL_LOG_DEBUG("AssetManager", "Evicting Asset '{}' (ID: {}) Size: {} bytes",
                asset ? asset->GetName() : "Unknown",
                (uint64_t)id,
                asset ? asset->GetMemoryUsage() : 0);
        });

        if (!executor) executor = IAssetExecutor::Create();
        {
            std::lock_guard lock(m_CacheMutex);
            m_Executor = std::move(executor);
        }
        m_Initialized = true;
        m_MetadataFileAccessCount = 0;
    }

    void AssetManager::Shutdown()
    {
        std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
        if (!m_Initialized) return;

        if (m_FileWatcher)
        {
            m_FileWatcher->Stop();
            m_FileWatcher.reset();
        }

        Ref<IAssetExecutor> executor;
        {
            std::lock_guard lock(m_CacheMutex);
            executor = std::move(m_Executor);
            m_LoadingAssets.clear();
            m_Pending.clear();
            m_PendingBytes = 0;
            m_Uploaders.clear();
        }
        executor->Shutdown();
        {
            std::lock_guard lock(m_CacheMutex);
            m_AssetCache.Clear();
        }
        {
            std::lock_guard<std::mutex> lock(m_CallbackMutex);
            m_ReloadCallbacks.clear();
            m_Notifications.clear();
        }

        AssetRegistry::Get().Clear();
        m_RootDirectory.clear();
        m_AssetFileResolver.reset();
        m_GraphicsAPI = RHI::GraphicsAPI::None;
        m_Initialized = false;
    }

    void AssetManager::WaitForIdle()
    {
        Ref<IAssetExecutor> executor;
        {
            std::lock_guard lock(m_CacheMutex);
            executor = m_Executor;
        }
        if (executor) executor->WaitForIdle();
        PublishPending(SIZE_MAX);
    }

    bool AssetManager::CancelLoad(UUID id)
    {
        std::lock_guard lock(m_CacheMutex);
        DropPending(id);
        return m_LoadingAssets.erase(id) != 0;
    }

    void AssetManager::SetAssetRoot(const std::filesystem::path& rootPath)
    {
        std::error_code error;
        m_RootDirectory = std::filesystem::weakly_canonical(std::filesystem::absolute(rootPath), error);
        if (error)
        {
            OPAL_ERROR("AssetManager", "Failed to resolve asset directory '{}': {}", rootPath.string(), error.message());
            m_RootDirectory.clear();
            return;
        }
        m_AssetFileResolver = IAssetFileResolver::Create(m_RootDirectory);
        OPAL_INFO("AssetManager", "Asset Directory set to: {}", m_RootDirectory.string());

        if (!std::filesystem::exists(m_RootDirectory))
        {
            OPAL_WARN("AssetManager", "Asset Directory does not exist!");
        }

        // Initialize File Watcher
        if (std::filesystem::exists(m_RootDirectory))
        {
            if (m_FileWatcher) m_FileWatcher->Stop();

            m_FileWatcher = CreateScope<FileSystemWatcher>(m_RootDirectory, [this](const std::filesystem::path& path, FileAction action)
            {
                this->OnAssetChange(path, action);
            });
            m_FileWatcher->Start();
        }
    }

    void AssetManager::SetAssetFileResolver(Ref<IAssetFileResolver> resolver)
    {
        if (!resolver) throw std::invalid_argument("Asset file resolver must not be null");
        m_AssetFileResolver = std::move(resolver);
    }

    void AssetManager::SetCacheSize(size_t sizeInBytes)
    {
        std::lock_guard<std::mutex> lock(m_CacheMutex);
        m_AssetCache.SetMaxMemory(sizeInBytes);
    }

    AssetManager::ReloadCallbackHandle AssetManager::AddReloadCallback(AssetReloadCallback callback)
    {
        std::lock_guard<std::mutex> lock(m_CallbackMutex);
        const ReloadCallbackHandle handle = m_NextReloadCallbackHandle++;
        m_ReloadCallbacks.emplace(handle, std::move(callback));
        return handle;
    }

    bool AssetManager::RemoveReloadCallback(ReloadCallbackHandle handle)
    {
        std::lock_guard<std::mutex> lock(m_CallbackMutex);
        return m_ReloadCallbacks.erase(handle) != 0;
    }

    bool AssetManager::EnqueueLoad(LoadRequest request, bool replace)
    {
        auto pending = CreateRef<LoadRequest>(std::move(request));
        Ref<IAssetExecutor> executor;
        {
            std::lock_guard lock(m_CacheMutex);
            executor = m_Executor;
            if (!executor) return false;
            uint32_t stableMagic = 0;
            if (replace)
            {
                if (auto loading = m_LoadingAssets.find(pending->ID); loading != m_LoadingAssets.end())
                    stableMagic = loading->second->Magic;
                if (auto resident = m_AssetCache.Get(pending->ID))
                    stableMagic = resident->GetMagic();
                if (!stableMagic) return false;
                DropPending(pending->ID);
                m_LoadingAssets.insert_or_assign(pending->ID, pending);
            }
            else if (m_AssetCache.Contains(pending->ID)
                || !m_LoadingAssets.try_emplace(pending->ID, pending).second) return true;

            if (stableMagic)
            {
                pending->Magic = stableMagic;
            }
            else
            {
                static std::atomic<uint32_t> nextMagic{ 1 };
                do { pending->Magic = nextMagic++; } while (!pending->Magic);
            }
        }

        try
        {
            if (executor->Submit([this, pending] {
                if (!IsCurrent(pending)) return;
                Ref<IAsset> asset;
                try { asset = Decode(pending); }
                catch (...) { OPAL_ERROR("AssetManager", "Decode failed for {}", pending->Path.string()); }
                Complete(pending, std::move(asset));
            })) return true;
        }
        catch (...)
        {
            Complete(pending, nullptr);
            throw;
        }
        Complete(pending, nullptr);
        return false;
    }

    bool AssetManager::IsCurrent(const Ref<LoadRequest>& request)
    {
        std::lock_guard lock(m_CacheMutex);
        auto it = m_LoadingAssets.find(request->ID);
        return it != m_LoadingAssets.end() && it->second == request;
    }

    std::optional<std::filesystem::path> AssetManager::ResolveFullPath(
        AssetType type, const std::filesystem::path& relativePath) const
    {
        if (!m_AssetFileResolver) return std::nullopt;
        return m_AssetFileResolver->Resolve(type, relativePath);
    }

    void AssetManager::OnAssetChange(const std::filesystem::path& path, FileAction action)
    {
        std::filesystem::path assetPath = path;
        const bool metadataChanged = assetPath.extension() == ".meta";
        if (metadataChanged) assetPath.replace_extension();

        AssetMetadata metadata;
        for (uint8_t value = static_cast<uint8_t>(AssetType::None) + 1;
             value < static_cast<uint8_t>(AssetType::Count); ++value)
        {
            const AssetType type = static_cast<AssetType>(value);
            const std::filesystem::path typeRoot = m_RootDirectory / Utils::AssetTypeToString(type);
            const std::filesystem::path relative = assetPath.lexically_relative(typeRoot);
            if (!relative.empty() && *relative.begin() != "..")
            {
                metadata = AssetRegistry::Get().FindByPath(type, relative);
                if (metadata.ID.IsValid()) break;
            }
        }

        if (!metadata.ID.IsValid()) return;
        if (metadataChanged || action == FileAction::Deleted)
        {
            // The first lookup writes a sidecar. Its watcher event must not
            // detach a live asset that is only requested once.
            AssetMetadata current;
            if (metadataChanged && action != FileAction::Deleted
                && AssetSerializer::TryLoadMetadata(assetPath, current)
                && current.ID == metadata.ID && current.Type == metadata.Type) return;
            CancelLoad(metadata.ID);
            AssetRegistry::Get().UnregisterAsset(metadata.ID);
            return;
        }
        if (action != FileAction::Modified) return;

        if (EnqueueLoad({ metadata.Type, metadata.FilePath, metadata.ID, 0 }, true))
            OPAL_INFO("AssetManager", "Reactive Reloading asset: {}", path.string());
    }

    Ref<IAsset> AssetManager::GetAssetFromCache(UUID id)
    {
        std::lock_guard<std::mutex> lock(m_CacheMutex);
        return m_AssetCache.Get(id);
    }

    bool AssetManager::IsAssetLoaded(UUID id)
    {
        std::lock_guard<std::mutex> lock(m_CacheMutex);
        return m_AssetCache.Contains(id);
    }

    AssetHandle AssetManager::GetAsset(AssetType type, const std::filesystem::path& path)
    {
        // Resolve path through redirectors in case the asset has moved
        std::filesystem::path resolvedPath = AssetRegistry::Get().ResolvePath(type, path);

        AssetMetadata metadata = AssetRegistry::Get().FindByPath(type, resolvedPath);

        const auto fullPath = ResolveFullPath(type, resolvedPath);
        if (!fullPath)
        {
            OPAL_ERROR("AssetManager", "Rejected asset path outside its type root: {}", path.string());
            return AssetHandle{ UUID::Invalid(), 0 };
        }

        if (!metadata.ID.IsValid())
        {
            ++m_MetadataFileAccessCount;
            if (!AssetSerializer::ResolveMetadata(*fullPath, type, metadata))
            {
                OPAL_ERROR("AssetManager", "Cannot resolve asset or metadata for '{}'", fullPath->string());
                return AssetHandle{ UUID::Invalid(), 0 };
            }
            metadata.FilePath = resolvedPath;
            if (!AssetRegistry::Get().RegisterAsset(metadata))
                return AssetHandle{ UUID::Invalid(), 0 };
        }

        // Check Cache & Loading Map
        {
            std::lock_guard<std::mutex> lock(m_CacheMutex);

            // Check Cache
            Ref<IAsset> cachedAsset = m_AssetCache.Get(metadata.ID);
            if (cachedAsset) return AssetHandle{ metadata.ID, cachedAsset->GetMagic() };

            // Check if already loading
            auto it = m_LoadingAssets.find(metadata.ID);
            if (it != m_LoadingAssets.end()) return AssetHandle{ metadata.ID, 0 };
        }

        if (!EnqueueLoad({ type, resolvedPath, metadata.ID, 0 }))
        {
            OPAL_ERROR("AssetManager", "Cannot load asset while the I/O executor is stopped: {}", fullPath->string());
            return AssetHandle{ UUID::Invalid(), 0 };
        }

        // Return 0 magic to indicate loading
        return AssetHandle{ metadata.ID, 0 };
    }

    Ref<IAsset> AssetManager::Decode(const Ref<LoadRequest>& request)
    {
        const auto& [type, path, id, magic] = *request;
        const char* typeString = Utils::AssetTypeToString(type);
        auto serializerIt = m_Serializers.find(type);
        if (serializerIt == m_Serializers.end())
        {
            OPAL_ERROR("AssetManager", "No serializer registered for AssetType='{}'", typeString);
            return nullptr;
        }

        const auto fullPath = ResolveFullPath(type, path);
        if (!fullPath)
        {
            OPAL_ERROR("AssetManager", "Rejected asset load outside its type root: {}", path.string());
            return nullptr;
        }

        std::ifstream stream(*fullPath, std::ios::binary | std::ios::ate);
        if (!stream)
        {
            OPAL_ERROR("AssetManager", "Failed to open file {}", fullPath->string());
            return nullptr;
        }

        const std::streampos end = stream.tellg();
        if (end <= 0)
        {
            OPAL_ERROR("AssetManager", "Read empty data or failed from file: {}", path.string());
            return nullptr;
        }

        const auto endOffset = static_cast<std::streamoff>(end);
        const uintmax_t fileSize = static_cast<uintmax_t>(endOffset);
        if (fileSize > std::numeric_limits<size_t>::max()
            || fileSize > static_cast<uintmax_t>(std::numeric_limits<std::streamsize>::max()))
        {
            OPAL_ERROR("AssetManager", "Asset file is too large to read safely: {}", fullPath->string());
            return nullptr;
        }

        Vector<char> data(static_cast<size_t>(endOffset));
        stream.seekg(0, std::ios::beg);

        constexpr size_t ReadChunkSize = 1024 * 1024;
        size_t offset = 0;
        while (offset < data.size())
        {
            if (!IsCurrent(request))
            {
                return nullptr;
            }

            const size_t bytesToRead = std::min(ReadChunkSize, data.size() - offset);
            stream.read(data.data() + offset, static_cast<std::streamsize>(bytesToRead));
            if (stream.gcount() != static_cast<std::streamsize>(bytesToRead))
            {
                OPAL_ERROR("AssetManager", "Failed while reading file: {}", fullPath->string());
                return nullptr;
            }
            offset += bytesToRead;
        }

        if (!IsCurrent(request))
        {
            return nullptr;
        }

        AssetMetadata metadata;
        metadata.ID = id;
        metadata.Type = type;
        metadata.FilePath = path;

        return serializerIt->second->Load(data, metadata);
    }

    void AssetManager::Complete(const Ref<LoadRequest>& request, Ref<IAsset> asset)
    {
        std::lock_guard lock(m_CacheMutex);
        auto it = m_LoadingAssets.find(request->ID);
        if (it == m_LoadingAssets.end() || it->second != request) return;
        const auto bytes = asset ? asset->GetMemoryUsage() : 0;
        if (!asset || bytes > m_AssetCache.GetMaxMemory() || bytes > m_PendingLimit - m_PendingBytes)
        {
            if (asset) OPAL_WARN("AssetManager", "Asset exceeds available memory budget: {}", request->Path.string());
            m_LoadingAssets.erase(it);
            return;
        }
        asset->SetMagic(request->Magic);
        m_Pending.push_back({ request, std::move(asset), bytes });
        m_PendingBytes += bytes;
    }

    void AssetManager::DropPending(UUID id)
    {
        for (auto it = m_Pending.begin(); it != m_Pending.end(); ++it)
        {
            if (it->Request->ID != id) continue;
            m_PendingBytes -= it->Bytes;
            m_Pending.erase(it);
            return;
        }
    }

    void AssetManager::SetUploader(AssetType type, PrepareUpload prepare)
    {
        std::lock_guard lock(m_CacheMutex);
        if (prepare) m_Uploaders[type] = std::move(prepare);
        else m_Uploaders.erase(type);
    }

    AssetManager::MemoryUsage AssetManager::GetMemoryUsage()
    {
        std::lock_guard lock(m_CacheMutex);
        return { m_AssetCache.GetUsage(), m_PendingBytes };
    }

    void AssetManager::SetMemoryLimits(size_t resident, size_t pending)
    {
        std::lock_guard lock(m_CacheMutex);
        if (pending < m_PendingBytes) throw std::invalid_argument("Pending uploads exceed new limit");
        m_PendingLimit = pending;
        m_AssetCache.SetMaxMemory(resident);
    }

    void AssetManager::PublishPending(size_t limit)
    {
        while (limit--)
        {
            Candidate candidate;
            {
                std::lock_guard lock(m_CacheMutex);
                if (m_Pending.empty()) break;
                candidate = std::move(m_Pending.front());
                m_Pending.pop_front();
            }

            const auto& request = candidate.Request;
            PrepareUpload prepare;
            {
                std::lock_guard lock(m_CacheMutex);
                if (auto it = m_Uploaders.find(request->Type); it != m_Uploaders.end())
                    prepare = it->second;
            }

            CommitUpload commit = [] {};
            if (prepare)
            {
                try { commit = prepare(candidate.Asset); }
                catch (...) { commit = {}; }
            }

            {
                std::lock_guard lock(m_CacheMutex);
                m_PendingBytes -= candidate.Bytes;
                auto it = m_LoadingAssets.find(request->ID);
                if (it == m_LoadingAssets.end() || it->second != request) continue;
                m_LoadingAssets.erase(it);
                if (!commit || candidate.Bytes > m_AssetCache.GetMaxMemory()) continue;
                m_AssetCache.Put(request->ID, candidate.Asset, candidate.Bytes);
            }
            commit();
            Notify(request->Type, request->ID);
        }
    }

    void AssetManager::Notify(AssetType type, UUID id)
    {
        std::lock_guard lock(m_CallbackMutex);
        if (m_ReloadCallbacks.empty()) return;
        auto& pending = m_Notifications.emplace_back(Notification{ type, id, {} });
        for (const auto& [handle, callback] : m_ReloadCallbacks)
            pending.Subscribers.push_back(handle);
    }

    void AssetManager::DispatchReloadCallbacks()
    {
        Vector<Notification> ready;
        {
            std::lock_guard lock(m_CallbackMutex);
            ready.swap(m_Notifications);
        }
        for (const auto& notification : ready)
        {
            for (auto handle : notification.Subscribers)
            {
                AssetReloadCallback callback;
                {
                    std::lock_guard lock(m_CallbackMutex);
                    auto it = m_ReloadCallbacks.find(handle);
                    if (it == m_ReloadCallbacks.end()) continue;
                    callback = it->second;
                }
                callback(notification.Type, notification.ID);
            }
        }
    }
}
