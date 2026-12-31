#include "mxpch.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"

#include "Mixture/Assets/Shaders/ShaderSerializer.hpp"
#include "Mixture/Assets/Textures/TextureSerializer.hpp"

#include "Mixture/Assets/Shaders/ShaderAsset.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include "Mixture/Render/ShaderLibrary.hpp"
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <mutex>
#include <span>

namespace Mixture
{
	void AssetManager::Init(Scope<IAssetExecutor> executor)
	{
		if (m_Initialized)
		{
			OPAL_LOG_DEBUG("AssetManager", "Init ignored because the service is already running.");
			return;
		}

		m_Serializers[AssetType::Shader] = CreateScope<ShaderSerializer>();
		m_Serializers[AssetType::Texture] = CreateScope<TextureSerializer>();
        m_Serializers[AssetType::Mesh] = CreateScope<RuntimeAssetSerializer>();
        m_Serializers[AssetType::Material] = CreateScope<RuntimeAssetSerializer>();

        m_AssetCache.SetEvictionCallback([this](const UUID& id, const Ref<IAsset>& asset)
        {
            Retire(asset);
            m_Revisions.erase(id);
            m_Dependencies.Replace(id, 0, {});
            OPAL_LOG_DEBUG("AssetManager", "Evicting Asset '{}' (ID: {}) Size: {} bytes",
                           asset ? asset->GetName() : "Unknown", static_cast<uint64_t>(id),
                           asset ? asset->GetMemoryUsage() : 0);
        });

		if (!executor)
			executor = IAssetExecutor::Create();
		{
			std::scoped_lock lock(m_CacheMutex);
			m_Executor = std::move(executor);
		}
		StartResidency();
        m_Initialized = true;
		m_MetadataFileAccessCount = 0;
	}

	void AssetManager::Shutdown()
	{
		if (!m_Initialized)
			return;

		StopResidency();
        if (m_FileWatcher)
		{
			m_FileWatcher->Stop();
			m_FileWatcher.reset();
		}

		Ref<IAssetExecutor> executor;
		{
			std::scoped_lock lock(m_CacheMutex);
			executor = std::move(m_Executor);
			m_LoadingAssets.clear();
			m_Pending.clear();
			m_PendingBytes = 0;
			m_Uploaders.clear();
		}
        executor->Shutdown();
        executor->WaitForDecodes();
        if (m_UploadContext)
        {
            try
            {
                m_UploadContext->GetDevice().WaitForIdle();
            }
            catch (const std::exception& error)
            {
                OPAL_ERROR("AssetManager", "Device wait failed on shutdown: {}", error.what());
            }
        }
        m_Uploads = {};
        m_UploadContext = nullptr;
        m_LastUploads = {};
		{
			std::scoped_lock lock(m_CacheMutex);
			m_AssetCache.Clear();
            m_Revisions.clear();
            m_Retired.clear();
            m_Cancelled.clear();
            m_ReservedGPU = 0;
            m_ReservedCPU = 0;
            m_AdmissionCursor = 0;
            m_Dependencies = {};
		}
		{
			std::scoped_lock lock(m_CallbackMutex);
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
        if (m_UploadContext && m_UploadContext->UploadConflict())
            throw std::logic_error("Asset drain requires an idle context. Release the drawable or command list first");
        CollectResidency();
		Ref<IAssetExecutor> executor;
		{
			std::scoped_lock lock(m_CacheMutex);
			executor = m_Executor;
		}
		while (executor)
        {
            executor->WaitForIdle();
            executor->WaitForDecodes();
            // A provider or publication callback can begin recording during a drain.
            if (m_UploadContext && m_UploadContext->UploadConflict())
                throw std::logic_error("Asset drain interrupted by an active drawable or command list");
            const auto report = PublishCandidates({.Candidates = SIZE_MAX,
                .Preparation = std::chrono::microseconds::max()});
            {
                std::scoped_lock lock(m_CacheMutex);
                if (!m_LastUploads.Outstanding)
                {
                    const bool retry = std::ranges::any_of(m_LoadingAssets, [this](const auto& entry)
                    {
                        return CanRetry(*entry.second);
                    });
                    if (!retry && (m_Pending.empty() || (report.Pressure && !report.Published)))
                        break;
                }
            }
            CollectResidency();
        }
	}

	bool AssetManager::ReloadAsset(UUID id)
    {
        const auto metadata = AssetRegistry::Get().GetMetadata(id);
        return metadata.ID.IsValid() &&
            EnqueueLoad({.Type = metadata.Type, .Path = metadata.FilePath, .ID = id, .Magic = 0}, true);
    }

    auto AssetManager::CancelLoad(UUID id) -> bool
	{
		std::scoped_lock lock(m_CacheMutex);
		DropPending(id);
		return m_LoadingAssets.erase(id) != 0;
	}

	void AssetManager::SetAssetRoot(const std::filesystem::path& rootPath)
	{
        const auto root = std::filesystem::weakly_canonical(std::filesystem::absolute(rootPath));
        if (m_AssetFileResolver)
        {
            if (root == m_RootDirectory)
                return;
            throw std::logic_error("Restart AssetManager before changing the asset root");
        }
        auto resolver = IAssetFileResolver::Create(root);
        m_RootDirectory = root;
        m_AssetFileResolver = std::move(resolver);
		OPAL_INFO("AssetManager", "Asset Directory set to: {}", m_RootDirectory.string());

		if (!std::filesystem::exists(m_RootDirectory))
		{
			OPAL_WARN("AssetManager", "Asset Directory does not exist!");
		}

		// Initialize File Watcher
		if (std::filesystem::exists(m_RootDirectory))
		{
			// Index persisted IDs at the startup boundary. Ticket collection only
            // consults the registry and never probes the filesystem.
            if (m_Executor)
            {
                if (!m_Executor->Submit([root = m_RootDirectory] { AssetRegistry::Get().IndexSidecars(root); }))
                    throw std::runtime_error("Cannot schedule asset catalog indexing");
                m_Executor->WaitForIdle();
            }

            m_FileWatcher = CreateScope<FileSystemWatcher>(m_RootDirectory, [this](const std::filesystem::path& path, FileAction action) -> void
														   {
                if (!m_Executor || !m_Executor->Submit([this, path, action] { OnAssetChange(path, action); }))
                    OPAL_WARN("AssetManager", "Watcher queue full: {}", path.string());
            });
			m_FileWatcher->Start();
		}
	}

	void AssetManager::SetAssetFileResolver(Ref<IAssetFileResolver> resolver)
	{
		if (!resolver)
			throw std::invalid_argument("Asset file resolver must not be null");
        if (m_AssetFileResolver)
        {
            if (m_AssetFileResolver == resolver)
                return;
            throw std::logic_error("Restart AssetManager before changing the asset resolver");
        }
        m_AssetFileResolver = std::move(resolver);
    }

	void AssetManager::SetCacheSize(size_t sizeInBytes)
	{
		std::scoped_lock lock(m_CacheMutex);
		m_AssetCache.SetMaxMemory(sizeInBytes);
	}

	auto AssetManager::AddReloadCallback(AssetReloadCallback callback) -> AssetManager::ReloadCallbackHandle
	{
		std::scoped_lock lock(m_CallbackMutex);
		const ReloadCallbackHandle handle = m_NextReloadCallbackHandle++;
		m_ReloadCallbacks.emplace(handle, std::move(callback));
		return handle;
	}

	auto AssetManager::RemoveReloadCallback(ReloadCallbackHandle handle) -> bool
	{
		std::scoped_lock lock(m_CallbackMutex);
		return m_ReloadCallbacks.erase(handle) != 0;
	}

	auto AssetManager::EnqueueLoad(LoadRequest request, bool replace) -> bool
	{
		auto pending = CreateRef<LoadRequest>(std::move(request));
		Ref<IAssetExecutor> executor;
		{
			std::scoped_lock lock(m_CacheMutex);
			executor = m_Executor;
			if (!executor)
				return false;
			uint32_t stableMagic = 0;
			if (replace)
			{
				if (auto loading = m_LoadingAssets.find(pending->ID); loading != m_LoadingAssets.end())
					stableMagic = loading->second->Magic;
				if (auto resident = m_AssetCache.Get(pending->ID))
					stableMagic = resident->GetMagic();
				if (!stableMagic)
					return false;
				DropPending(pending->ID);
				m_LoadingAssets.insert_or_assign(pending->ID, pending);
			}
			else
            {
                if (m_AssetCache.Contains(pending->ID))
                    return true;
                auto [it, inserted] = m_LoadingAssets.try_emplace(pending->ID, pending);
                if (!inserted)
                {
                    if (!pending->DemandOnly)
                        it->second->DemandOnly = false;
                    return true;
                }
            }

            pending->Sequence = m_NextCandidate++;
            pending->Admitted = m_Boundary;
            auto prior = m_Revisions.find(pending->ID);
            pending->Generation = prior == m_Revisions.end() ? pending->Sequence : prior->second.Generation;
            if (stableMagic)
			{
				pending->Magic = stableMagic;
			}
			else
			{
				static std::atomic<uint32_t> nextMagic{1};
				do
				{
					pending->Magic = nextMagic++;
				} while (!pending->Magic);
			}
		}

        return StartRead(executor, pending);
    }

    bool AssetManager::StartRead(const Ref<IAssetExecutor>& executor, const Ref<LoadRequest>& pending)
    {
        // Shutdown drains the reader before destroying the executor.
        return ReadAsync(*executor, pending, [this, pending, reader = executor.get()](OwnedBytes bytes)
        {
            uint32_t priority;
            {
                std::scoped_lock lock(m_CacheMutex);
                priority = pending->Priority;
            }
            return reader->ScheduleDecode([this, pending, data = std::move(bytes)]() mutable
            {
                Ref<IAsset> asset;
                try
                {
                    if (IsCurrent(pending))
                        asset = Decode(std::move(data), {pending->ID, pending->Type, pending->Path});
                    else
                        OwnedBytes{}.swap(data);
                }
                catch (...)
                {
                    OwnedBytes{}.swap(data);
                    OPAL_ERROR("AssetManager", "Decode failed for {}", pending->Path.string());
                }
                Complete(pending, std::move(asset));
            }, priority);
        });
    }

    bool AssetManager::ReadAsync(IAssetExecutor& executor, const Ref<LoadRequest>& request, ReadCallback callback)
    {
        try
        {
            if (executor.Submit([this, request, callback = std::move(callback)]
            {
                try
                {
                    if (!IsCurrent(request))
                        return;
                    auto bytes = Read(request);
                    if (!bytes.empty() && IsCurrent(request) && ReserveDecode(request, bytes) && callback(std::move(bytes)))
                        return;
                }
                catch (...)
                {
                    OPAL_ERROR("AssetManager", "Read failed for {}", request->Path.string());
                }
                Complete(request, nullptr);
            }))
                return true;
        }
        catch (...)
        {
            Complete(request, nullptr);
            throw;
        }
        Complete(request, nullptr);
        return false;
    }

	auto AssetManager::IsCurrent(const Ref<LoadRequest>& request) -> bool
	{
		std::scoped_lock lock(m_CacheMutex);
		auto it = m_LoadingAssets.find(request->ID);
		return it != m_LoadingAssets.end() && it->second == request;
	}

	auto AssetManager::ResolveFullPath(
		AssetType type, const std::filesystem::path& relativePath) const -> std::optional<std::filesystem::path>
	{
		if (!m_AssetFileResolver)
			return std::nullopt;
		return m_AssetFileResolver->Resolve(type, relativePath);
	}

	void AssetManager::OnAssetChange(const std::filesystem::path& path, FileAction action)
	{
		std::filesystem::path assetPath = path;
		const bool metadataChanged = assetPath.extension() == ".meta";
		if (metadataChanged)
			assetPath.replace_extension();

		AssetMetadata metadata;
		for (uint8_t value = static_cast<uint8_t>(AssetType::None) + 1;
			 value < static_cast<uint8_t>(AssetType::Count); ++value)
		{
			const auto type = static_cast<AssetType>(value);
			const std::filesystem::path typeRoot = m_RootDirectory / Utils::AssetTypeToString(type);
			const std::filesystem::path relative = assetPath.lexically_relative(typeRoot);
			if (!relative.empty() && *relative.begin() != "..")
			{
				metadata = AssetRegistry::Get().FindByPath(type, relative);
				if (metadata.ID.IsValid())
					break;
			}
		}

		if (!metadata.ID.IsValid())
			return;
		if (metadataChanged || action == FileAction::Deleted)
		{
			// The first lookup writes a sidecar. Its watcher event must not
			// detach a live asset that is only requested once.
			AssetMetadata current;
			if (metadataChanged && action != FileAction::Deleted && AssetSerializer::TryLoadMetadata(assetPath, current) && current.ID == metadata.ID && current.Type == metadata.Type)
				return;
			CancelLoad(metadata.ID);
			AssetRegistry::Get().UnregisterAsset(metadata.ID);
			return;
		}
		if (action != FileAction::Modified)
			return;

		if (ReloadAsset(metadata.ID))
			OPAL_INFO("AssetManager", "Reactive Reloading asset: {}", path.string());
	}

	auto AssetManager::GetAssetFromCache(UUID id) -> Ref<IAsset>
	{
		std::scoped_lock lock(m_CacheMutex);
		return m_AssetCache.Get(id);
	}

	auto AssetManager::IsAssetLoaded(UUID id) -> bool
	{
		std::scoped_lock lock(m_CacheMutex);
		return m_AssetCache.Contains(id);
	}

	auto AssetManager::GetAsset(AssetType type, const std::filesystem::path& path) -> AssetHandle
	{
		// Resolve path through redirectors in case the asset has moved
		std::filesystem::path resolvedPath = AssetRegistry::Get().ResolvePath(type, path);

		AssetMetadata metadata = AssetRegistry::Get().FindByPath(type, resolvedPath);

		const auto fullPath = ResolveFullPath(type, resolvedPath);
		if (!fullPath)
		{
			OPAL_ERROR("AssetManager", "Rejected asset path outside its type root: {}", path.string());
			return AssetHandle{.ID = UUID::Invalid(), .Magic = 0};
		}

		if (!metadata.ID.IsValid())
		{
			++m_MetadataFileAccessCount;
			if (!AssetSerializer::ResolveMetadata(*fullPath, type, metadata))
			{
				OPAL_ERROR("AssetManager", "Cannot resolve asset or metadata for '{}'", fullPath->string());
				return AssetHandle{.ID = UUID::Invalid(), .Magic = 0};
			}
			metadata.FilePath = resolvedPath;
			if (!AssetRegistry::Get().RegisterAsset(metadata))
				return AssetHandle{.ID = UUID::Invalid(), .Magic = 0};
		}

		// Check Cache & Loading Map
		{
			std::scoped_lock lock(m_CacheMutex);

			// Check Cache
			Ref<IAsset> cachedAsset = m_AssetCache.Get(metadata.ID);
			if (cachedAsset)
				return AssetHandle{.ID = metadata.ID, .Magic = cachedAsset->GetMagic()};

			// Check if already loading
			auto it = m_LoadingAssets.find(metadata.ID);
			if (it != m_LoadingAssets.end())
            {
                it->second->DemandOnly = false;
                return AssetHandle{.ID = metadata.ID, .Magic = 0};
            }
		}

		if (!EnqueueLoad({.Type = type, .Path = resolvedPath, .ID = metadata.ID, .Magic = 0}))
		{
			OPAL_ERROR("AssetManager", "Cannot load asset while the I/O executor is stopped: {}", fullPath->string());
			return AssetHandle{.ID = UUID::Invalid(), .Magic = 0};
		}

		// Return 0 magic to indicate loading
		return AssetHandle{.ID = metadata.ID, .Magic = 0};
	}

    auto AssetManager::Read(const Ref<LoadRequest>& request) -> OwnedBytes
    {
        const auto type = request->Type;
        const auto& path = request->Path;
		const auto fullPath = ResolveFullPath(type, path);
		if (!fullPath)
		{
			OPAL_ERROR("AssetManager", "Rejected asset load outside its type root: {}", path.string());
			return {};
		}

		std::ifstream stream(*fullPath, std::ios::binary | std::ios::ate);
		if (!stream)
		{
			OPAL_ERROR("AssetManager", "Failed to open file {}", fullPath->string());
			return {};
		}

		const std::streampos end = stream.tellg();
		if (end <= 0)
		{
			OPAL_ERROR("AssetManager", "Read empty data or failed from file: {}", path.string());
			return {};
		}

		const auto endOffset = static_cast<std::streamoff>(end);
		const auto fileSize = static_cast<uintmax_t>(endOffset);
		if (fileSize > std::numeric_limits<size_t>::max() || fileSize > static_cast<uintmax_t>(std::numeric_limits<std::streamsize>::max()))
		{
			OPAL_ERROR("AssetManager", "Asset file is too large to read safely: {}", fullPath->string());
			return {};
		}

        {
            std::scoped_lock lock(m_CacheMutex);
            if (fileSize > m_CompressedLimit ||
                ((type == AssetType::Material || type == AssetType::Mesh) && fileSize > 4096))
            {
                OPAL_WARN("AssetManager", "Input exceeds read budget: {}", path.string());
                return {};
            }
            if (fileSize > m_CompressedLimit - m_Compressed)
            {
                request->CompressedNeeded = static_cast<size_t>(fileSize);
                return {};
            }
            request->Compressed = static_cast<size_t>(fileSize);
            m_Compressed += request->Compressed;
        }
        OwnedBytes data(request->Compressed);
		stream.seekg(0, std::ios::beg);

		constexpr size_t ReadChunkSize = 1024 * 1024;
		size_t offset = 0;
		while (offset < data.size())
		{
			if (!IsCurrent(request))
			{
				return {};
			}

			const size_t bytesToRead = std::min(ReadChunkSize, data.size() - offset);
			stream.read(data.data() + offset, static_cast<std::streamsize>(bytesToRead));
			if (stream.gcount() != static_cast<std::streamsize>(bytesToRead))
			{
				OPAL_ERROR("AssetManager", "Failed while reading file: {}", fullPath->string());
				return {};
			}
			offset += bytesToRead;
		}

		if (!IsCurrent(request))
		{
			return {};
		}

        return data;
    }

    bool AssetManager::ReserveDecode(const Ref<LoadRequest>& request, const OwnedBytes& data)
    {
        // Account for the asset object and filename capacity in addition to payload.
        const auto name = request->Path.filename().string();
        if (name.size() > 4096)
            return false;
        const size_t overhead = 1024 + 2 * name.size();
        size_t payload = 0, scratch = 0;
        switch (request->Type)
        {
            case AssetType::Texture:
                payload = TextureSerializer::DecodedBytes(data, request->Path);
                if (!payload || payload > SIZE_MAX / 4)
                    return false;
                scratch = payload * 4;
                break;
            case AssetType::Shader:
                if (request->Path.extension() == ".slang")
                {
                    // Compiler output and transient storage are unknown until compilation.
                    payload = 16 * 1024 * 1024;
                    scratch = 64 * 1024 * 1024;
                    if (data.size() > scratch / 4)
                        return false;
                }
                else
                    payload = data.size();
                break;
            case AssetType::Material:
            case AssetType::Mesh:
                scratch = 4 * 4096;
                break;
            default:
                return false;
        }
        if (payload > SIZE_MAX - overhead)
            return false;
        const auto decoded = payload + overhead;
        std::scoped_lock lock(m_CacheMutex);
        auto it = m_LoadingAssets.find(request->ID);
        if (it == m_LoadingAssets.end() || it->second != request)
            return false;
        if (scratch > m_ScratchLimit || decoded > m_PendingLimit)
        {
            OPAL_WARN("AssetManager", "Decode exceeds memory budget: {}", request->Path.string());
            return false;
        }
        if (scratch > m_ScratchLimit - m_Scratch ||
            decoded > m_PendingLimit - m_PendingBytes - m_Decoded)
        {
            request->CompressedNeeded = data.size();
            request->ScratchNeeded = scratch;
            request->PendingNeeded = decoded;
            return false;
        }
        request->Scratch = scratch;
        request->Decoded = decoded;
        m_Scratch += scratch;
        m_Decoded += decoded;
        return true;
    }

    Ref<IAsset> AssetManager::Decode(OwnedBytes data, const AssetMetadata& metadata)
    {
        return m_Serializers.at(metadata.Type)->Load(data, metadata);
    }

	void AssetManager::Complete(const Ref<LoadRequest>& request, Ref<IAsset> asset)
	{
		std::scoped_lock lock(m_CacheMutex);
		m_Compressed -= request->Compressed;
        m_Scratch -= request->Scratch;
        m_Decoded -= request->Decoded;
        auto it = m_LoadingAssets.find(request->ID);
		if (it == m_LoadingAssets.end() || it->second != request)
			return;
        if (request->CompressedNeeded)
        {
            request->Compressed = request->Scratch = request->Decoded = 0;
            request->Deferred = true;
            return;
        }
		const auto bytes = asset ? asset->GetMemoryUsage() : 0;
		if (!asset || bytes > m_AssetCache.GetMaxMemory() || bytes > request->Decoded)
		{
			if (asset)
				OPAL_WARN("AssetManager", "Asset exceeds available memory budget: {}", request->Path.string());
			m_LoadingAssets.erase(it);
			return;
		}
		asset->SetMagic(request->Magic);
        try
        {
            m_Pending.push_back({.Request = request, .Asset = std::move(asset), .Bytes = bytes,
                                 .Sequence = request->Sequence, .Activation = {}});
        }
        catch (...)
        {
            m_LoadingAssets.erase(it);
            OPAL_ERROR("AssetManager", "Failed to queue decoded asset: {}", request->Path.string());
            return;
        }
		m_PendingBytes += bytes;
	}

	void AssetManager::DropPending(UUID id)
	{
		for (auto it = m_Pending.begin(); it != m_Pending.end(); ++it)
		{
			if (it->Request->ID != id)
				continue;
			m_PendingBytes -= it->Bytes;
            m_ReservedGPU -= it->ReservedGPU;
            if (it->ReservedGPU)
                m_ReservedCPU -= it->Bytes;
            // Cancellation can race preparation. Only the application thread may
            // inspect the new GPU handles, after the scheduler releases its ticket.
            if (it->Upload)
                m_Cancelled.push_back({it->Asset, it->Upload, it->Bytes + it->ReservedGPU});
            if (static_cast<size_t>(it - m_Pending.begin()) < m_AdmissionCursor)
                --m_AdmissionCursor;
            m_Pending.erase(it);
			return;
		}
	}

	void AssetManager::SetUploader(AssetType type, PrepareUpload prepare)
	{
		std::scoped_lock lock(m_CacheMutex);
		if (prepare)
			m_Uploaders[type] = std::move(prepare);
		else
			m_Uploaders.erase(type);
	}

	auto AssetManager::GetMemoryUsage() -> AssetManager::MemoryUsage
	{
		std::scoped_lock lock(m_CacheMutex);
		return {.Resident = m_AssetCache.GetUsage(), .Pending = m_PendingBytes,
                .Compressed = m_Compressed, .Scratch = m_Scratch, .Decoded = m_Decoded,
                .Retiring = RetiringBytes(), .ReservedGPU = m_ReservedGPU};
	}

	void AssetManager::SetMemoryLimits(size_t resident, size_t pending)
	{
		std::scoped_lock lock(m_CacheMutex);
		if (pending < m_PendingBytes + m_Decoded)
			throw std::invalid_argument("Pending uploads exceed new limit");
		m_PendingLimit = pending;
		m_AssetCache.SetMaxMemory(resident);
	}

	ResidencySnapshot AssetManager::QueryResidency(UUID id)
    {
        auto snapshot = DemandSnapshot(id);
        snapshot.Pending.reset();
        std::scoped_lock lock(m_CacheMutex);
        if (m_LoadingAssets.contains(id))
            snapshot.Pending = ResidencyDetail{};
        if (auto asset = m_AssetCache.Get(id))
        {
            snapshot.Active = ResidencyDetail{};
            snapshot.Pin = asset;
            if (auto material = std::dynamic_pointer_cast<const Material>(asset))
                snapshot.Bindings = material->Bindings();
            snapshot.Revision = m_Revisions.at(id).Revision;
        }
        return snapshot;
    }

    RevisionPin AssetManager::PinResident(UUID id)
    {
        std::scoped_lock lock(m_CacheMutex);
        auto current = m_Revisions.find(id);
        if (current == m_Revisions.end())
            return {};
        RevisionPin pin{m_AssetCache.Get(id), current->second.Generation, current->second.Revision};
        if (auto material = std::dynamic_pointer_cast<const Material>(pin.Asset))
            pin.Bindings = material->Bindings();
        return pin;
    }

    void AssetManager::Retire(const Ref<IAsset>& asset)
    {
        // A command buffer can retain an individual allocation beyond its CPU owner.
        m_Retired.push_back({asset, asset->GetMemoryUsage()});
        auto track = [this](const auto& resource, size_t bytes)
        {
            const auto native = resource->UploadDestination();
            m_Retired.push_back({native.expired() ? std::weak_ptr<void>(resource) : native, bytes});
        };
        if (auto image = std::dynamic_pointer_cast<TextureAsset>(asset); image && image->Texture)
            track(image->Texture, image->GetDataSize());
        if (auto mesh = std::dynamic_pointer_cast<MeshAsset>(asset))
        {
            if (mesh->VertexBuffer)
                track(mesh->VertexBuffer, sizeof(mesh->Vertices));
            if (mesh->IndexBuffer)
                track(mesh->IndexBuffer, sizeof(mesh->Indices));
        }
    }

    size_t AssetManager::RetiringBytes()
    {
        std::erase_if(m_Retired, [](const auto& allocation) { return allocation.Owner.expired(); });
        size_t total = 0;
        for (const auto& upload : m_Cancelled)
            total += upload.Bytes;
        for (const auto& allocation : m_Retired)
            total += allocation.Bytes;
        return total;
    }

    bool AssetManager::MakeRoom(UUID id, uint64_t priority, size_t bytes)
    {
        const auto maximum = m_AssetCache.GetMaxMemory();
        if (bytes > maximum || m_ReservedGPU > maximum - bytes || m_ReservedCPU > maximum - bytes - m_ReservedGPU)
            return false;
        const auto available = maximum - bytes - m_ReservedGPU - m_ReservedCPU;
        while (m_AssetCache.GetUsage() + RetiringBytes() > available)
        {
            if (!m_AssetCache.EvictLowest([&](UUID key, const Ref<IAsset>& asset) -> uint64_t
            {
                if (key == id || asset.use_count() > 1 || m_LoadingAssets.contains(key))
                    return UINT64_MAX;
                const auto demand = DemandSnapshot(key);
                // Protect peers from ping-pong and recently published detail for one boundary.
                if ((demand.DemandCount && demand.Priority >= priority) ||
                    m_Boundary - m_Revisions.at(key).Boundary < 2)
                    return UINT64_MAX;
                return demand.DemandCount ? uint64_t(demand.Priority) + 1 : 0;
            }))
                return false;
        }
        return true;
    }

    void AssetManager::SetReadLimits(size_t compressed, size_t scratch)
    {
        std::scoped_lock lock(m_CacheMutex);
        if (compressed < m_Compressed || scratch < m_Scratch)
            throw std::invalid_argument("Read reservations exceed new limits");
        m_CompressedLimit = compressed;
        m_ScratchLimit = scratch;
    }

    void AssetManager::ExpandDependencies(std::vector<Demand>& demands)
    {
        std::scoped_lock lock(m_CacheMutex);
        AssetDependencies staged;
        for (auto& candidate : m_Pending)
        {
            if (auto surface = std::dynamic_pointer_cast<RuntimeMaterial>(candidate.Asset))
            {
                staged.Replace(surface->GetID(), candidate.Sequence,
                               {surface->Dependencies.begin(), surface->Dependencies.end()});
                // Legacy path loads and watcher replacements have no ticket.
                if (!candidate.Request->DemandOnly)
                    demands.push_back({surface->GetID(), {}, candidate.Request->Priority});
            }
        }
        for (auto& candidate : m_Pending)
        {
            if (candidate.Request->Type != AssetType::Material)
                continue;
            candidate.Activation = staged.ResolveDependencies(candidate.Request->ID, candidate.Sequence);
            candidate.Expanded = true;
            if (!candidate.Activation.Cycle.empty())
            {
                std::string path;
                for (UUID id : candidate.Activation.Cycle)
                    path += (path.empty() ? "" : " -> ") + std::to_string(uint64_t(id));
                OPAL_ERROR("AssetManager", "Required dependency cycle: {}", path);
                candidate.Activation.Edges.clear();
            }
        }

        // Walk the union during reload so the active revision remains supported.
        std::unordered_map<UUID, uint32_t> visited;
        for (size_t index = 0; index < demands.size(); ++index)
        {
            const auto demand = demands[index];
            auto [it, inserted] = visited.try_emplace(demand.ID, demand.Priority);
            if (!inserted && it->second >= demand.Priority)
                continue;
            it->second = demand.Priority;
            for (const auto* graph : {&m_Dependencies, &staged})
            {
                for (const auto& edge : graph->Edges(demand.ID))
                {
                    if (AssetRegistry::Get().Matches(edge.ID, edge.Type))
                        demands.push_back({edge.ID, {}, demand.Priority});
                }
            }
        }
        // Reads already admitted can still change priority before CPU scheduling.
        for (const auto& [id, priority] : visited)
            if (auto it = m_LoadingAssets.find(id); it != m_LoadingAssets.end())
                it->second->Priority = priority;
    }

    bool AssetManager::PrepareBindings(const Ref<IAsset>& asset,
                                      std::vector<std::pair<Ref<Material>, MaterialBindings>>& changes)
    {
        if (auto surface = std::dynamic_pointer_cast<RuntimeMaterial>(asset))
        {
            const auto& [required, optional] = surface->Dependencies;
            auto shader = std::dynamic_pointer_cast<ShaderAsset>(m_AssetCache.Get(required.ID));
            if (!shader || !AssetRegistry::Get().Matches(required.ID, required.Type) ||
                !ShaderLibrary::SupportsSurface(*shader))
                return false;
            auto texture = AssetRegistry::Get().Matches(optional.ID, optional.Type)
                ? std::dynamic_pointer_cast<TextureAsset>(m_AssetCache.Get(optional.ID)) : nullptr;
            changes.emplace_back(surface, MaterialBindings{shader, texture ? texture : Material::DefaultTexture()});
            return true;
        }

        for (UUID id : m_Dependencies.Dependents(asset->GetID()))
        {
            auto surface = std::dynamic_pointer_cast<RuntimeMaterial>(m_AssetCache.Get(id));
            if (!surface)
                continue;
            auto bindings = surface->Bindings();
            if (surface->Dependencies[0].ID == asset->GetID())
            {
                auto shader = std::dynamic_pointer_cast<ShaderAsset>(asset);
                if (!shader || !ShaderLibrary::SupportsSurface(*shader))
                    return false;
                bindings.Shader = shader;
            }
            else if (auto texture = std::dynamic_pointer_cast<TextureAsset>(asset))
                bindings.Texture = texture;
            else
                continue;
            changes.emplace_back(surface, std::move(bindings));
        }
        return true;
    }

    bool AssetManager::CanRetry(const LoadRequest& request) const
    {
        if (!request.Deferred)
            return false;
        // Recheck permanently oversized requests in the reader after a limit reduction.
        if (request.CompressedNeeded > m_CompressedLimit || request.ScratchNeeded > m_ScratchLimit ||
            request.PendingNeeded > m_PendingLimit)
            return true;
        return request.CompressedNeeded <= m_CompressedLimit - m_Compressed &&
               request.ScratchNeeded <= m_ScratchLimit - m_Scratch &&
               request.PendingNeeded <= m_PendingLimit - m_PendingBytes - m_Decoded;
    }

    void AssetManager::CollectResidency()
    {
        // Snapshot before admission so even synchronous executors retry at most once per boundary.
        std::vector<Ref<LoadRequest>> retries;
        Ref<IAssetExecutor> executor;
        {
            std::scoped_lock lock(m_CacheMutex);
            executor = m_Executor;
            for (const auto& [id, request] : m_LoadingAssets)
            {
                if (CanRetry(*request))
                    retries.push_back(request);
            }
        }
        CollectDemand([this](UUID id, uint32_t priority)
        {
            {
                std::scoped_lock lock(m_CacheMutex);
                if (m_AssetCache.Contains(id) || m_LoadingAssets.contains(id))
                    return Admission::Existing;
            }
            const auto metadata = AssetRegistry::Get().GetMetadata(id);
            if (metadata.ID.IsValid() && EnqueueLoad({metadata.Type, metadata.FilePath, id, 0, priority, true}))
                return Admission::Started;
            return Admission::Failed;
        }, [this](UUID id)
        {
            std::scoped_lock lock(m_CacheMutex);
            auto it = m_LoadingAssets.find(id);
            if (it != m_LoadingAssets.end() && it->second->DemandOnly)
            {
                DropPending(id);
                m_LoadingAssets.erase(it);
            }
        }, [this](std::vector<Demand>& demands) { ExpandDependencies(demands); });
        for (const auto& request : retries)
        {
            {
                std::scoped_lock lock(m_CacheMutex);
                auto it = m_LoadingAssets.find(request->ID);
                if (it == m_LoadingAssets.end() || it->second != request || !request->Deferred)
                    continue;
                request->Deferred = false;
                request->CompressedNeeded = request->ScratchNeeded = request->PendingNeeded = 0;
            }
            StartRead(executor, request);
        }
    }

    void AssetManager::ConfigureUploads(RHI::IGraphicsContext& context)
    {
        auto& device = context.GetDevice();
        m_Uploads.SetBackend([&context] { return context.CanSubmitUploads(); },
            [&context] { return context.SubmitPendingUploads(); },
            [&device](const auto& uses) { return device.IsComplete(uses); });
        m_UploadContext = &context;
        SetUploader(AssetType::Texture, [&device](const Ref<IAsset>& asset) -> CommitUpload
        {
            auto image = std::dynamic_pointer_cast<TextureAsset>(asset);
            if (!image)
                return {};
            RHI::TextureDesc desc{image->GetWidth(), image->GetHeight(), image->GetFormat()};
            desc.DebugName = image->GetName();
            desc.Usage |= RHI::TextureUsage::TransferSource;
            auto texture = device.CreateTexture(desc,
                {static_cast<const std::byte*>(image->GetData()), image->GetDataSize()});
            if (!texture)
                return {};
            // This candidate is private until the scheduler observes completion.
            image->Texture = std::move(texture);
            return [image] {};
        });
        SetUploader(AssetType::Mesh, [&device](const Ref<IAsset>& asset) -> CommitUpload
        {
            auto mesh = std::dynamic_pointer_cast<MeshAsset>(asset);
            if (!mesh)
                return {};
            const auto vertices = std::as_bytes(std::span(mesh->Vertices));
            const auto indices = std::as_bytes(std::span(mesh->Indices));
            auto vertex = device.CreateBuffer({vertices.size(), RHI::BufferUsage::Vertex}, vertices);
            if (!vertex)
                return {};
            Ref<RHI::IBuffer> index;
            try
            {
                index = device.CreateBuffer({indices.size(), RHI::BufferUsage::Index}, indices);
            }
            catch (const RHI::UploadBusy&)
            {
                // Vulkan already recorded the vertex copy. It must drain before the retry.
                throw RHI::UploadBusy(vertices.size());
            }
            if (!index)
                return {};
            mesh->VertexBuffer = std::move(vertex);
            mesh->IndexBuffer = std::move(index);
            return [mesh] {};
        });
    }

    void AssetManager::PublishPending(size_t limit)
    {
        CollectResidency();
        PublishCandidates({.Candidates = limit, .Preparation = std::chrono::microseconds::max()});
    }

    PublicationReport AssetManager::PublishReady(PublicationBudget budget)
    {
        CollectResidency();
        auto report = PublishCandidates(budget);
        report.Notified = DispatchNotifications(budget.Notifications);
        return report;
    }

    PublicationReport AssetManager::PublishCandidates(PublicationBudget budget)
    {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        auto elapsed = [&] { return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start); };
        using Microseconds = std::chrono::microseconds;
        const auto window = std::max(Microseconds::zero(), budget.Preparation);
        const auto quarter = window / 4 + Microseconds(window.count() % 4 != 0);
        auto limit = budget.Candidates;
        PublicationReport report;
        size_t remaining;
        {
            std::scoped_lock lock(m_CacheMutex);
            ++m_Boundary;
            remaining = m_Pending.size();
            // Charge blocked inspections too. Resume at the next candidate so
            // even a long prefix of pinned uploads cannot starve later work.
            const auto scans = std::min(limit, remaining);
            while (report.AdmissionScans < scans && elapsed() < quarter)
            {
                if (m_AdmissionCursor >= remaining)
                    m_AdmissionCursor = 0;
                auto& candidate = m_Pending[m_AdmissionCursor++];
                ++report.AdmissionScans;
                auto it = m_Uploaders.find(candidate.Request->Type);
                if (candidate.Upload || it == m_Uploaders.end())
                    continue;
                size_t bytes = candidate.Bytes;
                if (auto texture = std::dynamic_pointer_cast<TextureAsset>(candidate.Asset))
                    bytes = texture->GetDataSize();
                else if (auto mesh = std::dynamic_pointer_cast<MeshAsset>(candidate.Asset))
                    bytes = sizeof(mesh->Vertices) + sizeof(mesh->Indices);
                const auto gpu = m_UploadContext && (candidate.Request->Type == AssetType::Texture ||
                    candidate.Request->Type == AssetType::Mesh) ? bytes : 0;
                if (gpu && !MakeRoom(candidate.Request->ID, candidate.Request->EffectivePriority(m_Boundary),
                              gpu + candidate.Bytes))
                {
                    report.Pressure = true;
                    continue;
                }
                candidate.Upload = m_Uploads.Enqueue(bytes,
                    [this, request = candidate.Request, asset = candidate.Asset, prepare = it->second]() -> CommitUpload
                {
                    {
                        std::scoped_lock guard(m_CacheMutex);
                        auto active = m_LoadingAssets.find(request->ID);
                        std::vector<std::pair<Ref<Material>, MaterialBindings>> bindings;
                        if (active == m_LoadingAssets.end() || active->second != request ||
                            !PrepareBindings(asset, bindings))
                            return {};
                    }
                    return prepare(asset);
                });
                candidate.ReservedGPU = gpu;
                m_ReservedGPU += gpu;
                if (gpu)
                    m_ReservedCPU += candidate.Bytes;
            }
        }
        UploadBudget upload{.Candidates = limit};
        // Leave a portion of the window for ready work even under sustained pressure.
        upload.Preparation = std::min(upload.Preparation, std::max(quarter, window / 2));
        m_LastUploads = m_Uploads.Pump(upload);
        {
            std::scoped_lock lock(m_CacheMutex);
            std::erase_if(m_Cancelled, [this](const CancelledUpload& cancelled)
            {
                if (!cancelled.Result.expired())
                    return false;
                Retire(cancelled.Asset);
                return true;
            });
            RetiringBytes();
        }
        const auto publicationStart = elapsed();
        const auto publicationWindow = std::max(quarter, window - publicationStart);
        while (remaining-- && limit && elapsed() - publicationStart < publicationWindow)
        {
			Candidate candidate;
			{
				std::scoped_lock lock(m_CacheMutex);
				if (m_Pending.empty())
					break;
				auto& front = m_Pending.front();
                const bool waitingForUpload = front.Upload ? !front.Upload->Ready : m_Uploaders.contains(front.Request->Type);
                const bool waitingForBindings = front.Request->Type == AssetType::Material &&
                    (!front.Expanded || std::ranges::any_of(front.Activation.Edges, [&](const auto& edge)
                    {
                        return edge.Kind == DependencyKind::Required && !m_AssetCache.Contains(edge.ID) &&
                               m_LoadingAssets.contains(edge.ID) && AssetRegistry::Get().Matches(edge.ID, edge.Type);
                    }));
                const bool blocked = !waitingForUpload && !waitingForBindings &&
                    (!front.Upload || front.Upload->CommitReady) &&
                    !MakeRoom(front.Request->ID, front.Request->EffectivePriority(m_Boundary),
                              front.ReservedGPU ? 0 : front.Bytes);
                report.Pressure |= blocked;
                if (blocked || waitingForUpload || waitingForBindings)
                {
                    // Preserve the next admission position while rotating past
                    // parents whose children must publish first.
                    m_Pending.push_back(std::move(front));
                    m_Pending.pop_front();
                    m_AdmissionCursor = m_AdmissionCursor ? m_AdmissionCursor - 1 : m_Pending.size() - 1;
                    continue;
                }
                candidate = std::move(front);
                m_Pending.pop_front();
                if (m_AdmissionCursor)
                    --m_AdmissionCursor;
                --limit;
			}

			const auto& request = candidate.Request;
            std::vector<std::pair<Ref<Material>, MaterialBindings>> changes;
            bool compatible = false;
			{
				std::scoped_lock lock(m_CacheMutex);
                compatible = candidate.Activation.Cycle.empty() && PrepareBindings(candidate.Asset, changes);
			}

            // Native shader and pipeline replacement is synchronous. Prepare here so
            // a deferred upload cannot commit a snapshot of an earlier frame's cache.
            std::function<uint64_t()> shaderSwap;
            uint64_t shaderGeneration = 0;
            CommitUpload commit = [] {};
            if (!compatible)
            {
                OPAL_WARN("AssetManager", "Missing or incompatible material binding for {}", request->Path.string());
                commit = {};
            }
            else if (candidate.Upload)
                commit = std::move(candidate.Upload->CommitReady);
            if (commit && IsCurrent(request))
                commit();
            else
                commit = {};

            if (commit && request->Type == AssetType::Shader && this == &AssetManager::Get() &&
                ShaderLibrary::IsInitialized())
            {
                try
                {
                    shaderSwap = ShaderLibrary::Prepare(candidate.Asset);
                }
                catch (const std::exception& error)
                {
                    OPAL_ERROR("AssetManager", "Shader preparation failed: {}", error.what());
                }
                if (!shaderSwap)
                    commit = {};
            }

			{
				std::scoped_lock lock(m_CacheMutex);
                m_PendingBytes -= candidate.Bytes;
                m_ReservedGPU -= candidate.ReservedGPU;
                if (candidate.ReservedGPU)
                    m_ReservedCPU -= candidate.Bytes;
                auto it = m_LoadingAssets.find(request->ID);
                if (it == m_LoadingAssets.end() || it->second->Sequence != candidate.Sequence)
                {
                    Retire(candidate.Asset);
                    continue;
                }
                m_LoadingAssets.erase(it);
                auto prior = m_Revisions.find(request->ID);
                if (!commit || (prior != m_Revisions.end() && prior->second.Generation != request->Generation) ||
                    !MakeRoom(request->ID, request->EffectivePriority(m_Boundary),
                              candidate.Bytes + candidate.ReservedGPU))
                {
                    Retire(candidate.Asset);
                    continue;
                }

                // Build fallible reverse edges before replacing any visible binding.
                std::optional<AssetDependencies> staged;
                if (request->Type == AssetType::Material)
                {
                    staged.emplace(m_Dependencies);
                    staged->Replace(request->ID, m_NextRevision, std::move(candidate.Activation.Edges));
                }
                if (auto old = m_AssetCache.Get(request->ID))
                    Retire(old);
                auto [record, inserted] = m_Revisions.try_emplace(request->ID);
                try
                {
                    m_AssetCache.Put(request->ID, candidate.Asset, candidate.Bytes + candidate.ReservedGPU);
                }
                catch (...)
                {
                    if (inserted)
                        m_Revisions.erase(record);
                    throw;
                }
                // Only the internal, prebuilt cache swap runs under this lock.
                // Private upload hooks ran before the lock. Subscribers run after release.
                if (shaderSwap)
                    shaderGeneration = shaderSwap();
                record->second = {request->Generation, m_NextRevision++, m_Boundary};
                if (staged)
                    m_Dependencies = std::move(*staged);
                for (auto& [material, bindings] : changes)
                {
                    material->m_Bindings = std::move(bindings);
                    if (material->GetID() != request->ID)
                    {
                        auto& dependent = m_Revisions.at(material->GetID());
                        dependent.Revision = m_NextRevision++;
                        dependent.Boundary = m_Boundary;
                        m_Dependencies.AdvanceRevision(material->GetID(), dependent.Revision);
                    }
                }
			}
            if (shaderGeneration)
                OPAL_INFO("AssetManager", "Reloaded Shader Asset: {} generation {}",
                          static_cast<uint64_t>(request->ID), shaderGeneration);
            ++report.Published;
			Notify(request->Type, request->ID);
        }
        CompleteDemand([this](UUID id)
        {
            std::scoped_lock lock(m_CacheMutex);
            if (m_AssetCache.Contains(id))
                return ResidencyStatus::Published;
            return m_LoadingAssets.contains(id) ? ResidencyStatus::Pending : ResidencyStatus::Failed;
        });
        {
            std::scoped_lock lock(m_CacheMutex);
            report.Deferred = m_Pending.size();
            for (const auto& [id, request] : m_LoadingAssets)
            {
                if (request->Deferred)
                {
                    ++report.Deferred;
                    report.Pressure = true;
                }
            }
        }
        return report;
    }

    void AssetManager::Notify(AssetType type, UUID id)
	{
		std::scoped_lock lock(m_CallbackMutex);
		if (m_ReloadCallbacks.empty())
			return;
		auto& pending = m_Notifications.emplace_back(Notification{.Type = type, .ID = id, .Subscribers = {}});
		for (const auto& [handle, callback] : m_ReloadCallbacks)
			pending.Subscribers.push_back(handle);
	}

    void AssetManager::DispatchReloadCallbacks()
    {
        DispatchNotifications(std::chrono::microseconds::max());
    }

    size_t AssetManager::DispatchNotifications(std::chrono::microseconds budget)
    {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        size_t count = 0;
        while (std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start) < budget)
        {
            AssetReloadCallback callback;
            UUID id = 0;
            AssetType type;
            {
                std::scoped_lock lock(m_CallbackMutex);
                if (m_Notifications.empty())
                    break;
                auto& next = m_Notifications.front();
                id = next.ID;
                type = next.Type;
                auto it = m_ReloadCallbacks.find(next.Subscribers.back());
                if (it != m_ReloadCallbacks.end())
                    callback = it->second;
                next.Subscribers.pop_back();
                if (next.Subscribers.empty())
                    m_Notifications.pop_front();
            }
            if (callback)
            {
                callback(type, id);
                ++count;
            }
        }
        return count;
    }
} // namespace Mixture
