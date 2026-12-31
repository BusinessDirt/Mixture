#pragma once

/**
 * @file AssetManager.hpp
 * @brief Singleton class for managing asset loading and retrieval.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Assets/IAsset.hpp"
#include "Mixture/Assets/UploadScheduler.hpp"
#include "Mixture/Assets/AssetDependencies.hpp"
#include "Mixture/Assets/ResidencyManager.hpp"
#include "Mixture/Assets/AssetExecutor.hpp"
#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Assets/AssetFileResolver.hpp"
#include "Mixture/Core/Memory/LRUCache.hpp"

#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include "Mixture/Util/FileSystemWatcher.hpp"

#include <array>
#include <chrono>
#include <deque>
#include <memory>
#include <vector>
#include <functional>
#include <utility>
#include <tuple>
#include <mutex>
#include <thread>
#include <queue>
#include <condition_variable>
#include <unordered_set>
#include <optional>
#include <stdexcept>

namespace Mixture
{
	/**
	 * @brief Manages the lifecycle and loading of assets.
	 *
	 * Handles loading assets from disk, caching them, and providing access via handles.
	 * Uses a dedicated I/O thread to prevent blocking the main TaskSystem.
	 */
	class AssetManager : public ResidencyManager
	{
	public:
		/**
		 * @brief Gets the singleton instance of the AssetManager.
		 *
		 * @return AssetManager& Reference to the instance.
		 */
		static AssetManager& Get()
		{
			static AssetManager instance;
			return instance;
		}

		AssetManager()
			: m_AssetCache(512 * 1024 * 1024) // 512MB Asset Cache by default
		{
		}

		~AssetManager()
		{
			Shutdown();
		}

		/**
		 * @brief On the application thread, initializes the AssetManager, registers loaders, and starts the I/O thread.
		 */
		void Init(Scope<IAssetExecutor> executor = {});

		/**
		 * @brief On the application thread, drains reads and decodes before releasing resources.
		 */
		void Shutdown();

		/** @brief Returns whether the manager currently owns a running I/O service. */
		bool IsInitialized() const
		{
			return m_Initialized.load();
		}

        // The application thread prepares GPU work outside locks. An empty
        // result rejects the candidate. After physical completion the hook
        // finalizes private data before native activation and public replacement.
        // It must not throw, publish externally or reenter publication.
		using CommitUpload = std::function<void()>;
		using PrepareUpload = std::function<CommitUpload(const Ref<IAsset>&)>;
		void SetUploader(AssetType type, PrepareUpload prepare);
        /** Configure on the application thread outside publication. Called without locks
         * after preparation and before cache replacement. Throw to reject the candidate.
         */
        void SetUploadSubmission(std::function<void()> submit)
        {
            m_Uploads.SetBackend([] { return true; }, [submit = std::move(submit)]
            {
                if (submit)
                    submit();
                return RHI::QueueToken{};
            }, [](const auto&) { return true; });
            m_UploadContext = nullptr;
        }

        /** Thread-safe. Last collected demand plus live cache state. Pin holds the selected revision. */
        ResidencySnapshot QueryResidency(UUID id);

        /** Application-thread setup. The context must outlive Shutdown and all GPU asset pins. */
        void ConfigureUploads(RHI::IGraphicsContext& context);
        /** Application-thread custom upload queue. Drain before replacing the backend. */
        void SetUploadBackend(std::function<RHI::QueueToken()> submit,
                              std::function<bool(const RHI::CompletionSet&)> complete)
        {
            m_Uploads.SetBackend([] { return true; }, std::move(submit), std::move(complete));
            m_UploadContext = nullptr;
        }
        /** Thread-safe snapshot. The selected allocation survives eviction. */
        RevisionPin PinResident(UUID id);
        /** Application thread. Collect, publish, then dispatch surviving subscribers outside locks. */
        PublicationReport PublishReady(PublicationBudget budget);
        void PublishPending(size_t limit = 8);
        /** Application-thread snapshot from the last publication boundary. */
        UploadReport LastUploads() const { return m_LastUploads; }

		struct MemoryUsage
		{
			size_t Resident, Pending, Compressed = 0, Scratch = 0, Decoded = 0;
            size_t Retiring = 0, ReservedGPU = 0;
            /** Live CPU and GPU payloads, outstanding GPU reservations and retired pins.
             * Pending CPU candidates and decode work use separate budgets. */
            size_t Committed() const { return Resident + Retiring + ReservedGPU; }

            /** Preserve the original resident/pending decomposition. Extra counters are named only. */
            template<size_t I>
            size_t& get() & noexcept
            {
                static_assert(I < 2);
                return I == 0 ? Resident : Pending;
            }

            template<size_t I>
            const size_t& get() const & noexcept
            {
                static_assert(I < 2);
                return I == 0 ? Resident : Pending;
            }

            template<size_t I>
            size_t&& get() && noexcept
            {
                return std::move(get<I>());
            }

            template<size_t I>
            const size_t&& get() const && noexcept
            {
                return std::move(get<I>());
            }
		};

		MemoryUsage GetMemoryUsage();
		void SetMemoryLimits(size_t resident, size_t pending);
        /** Set input and decoder scratch budgets. Throws if outstanding reads exceed either limit. */
        void SetReadLimits(size_t compressed, size_t scratch);

		/** Application thread only. Finish decoding and publish all ready uploads.
         * Capacity-blocked work stays pending until a later boundary.
         * Throws std::logic_error during recording or with a live drawable.
         * Release the conflicting lease or command list before retrying. */
		void WaitForIdle();

		/** @brief Cancels a queued or active asset load. */
		bool CancelLoad(UUID id);

        /** Queue replacement of a known resident or loading asset. A rejected
         * request or incompatible candidate leaves the resident untouched. */
        bool ReloadAsset(UUID id);

		/**
		 * @brief Bind the root on the application thread before requesting assets.
         * Repeating the same canonical root is harmless. Switching roots or replacing
         * a custom resolver throws std::logic_error until Shutdown and Init.
		 *
		 * @param rootPath The root directory path.
		 */
		void SetAssetRoot(const std::filesystem::path& rootPath);

		/** Bind a shared resolver during application-thread setup. Replacing a
         * bound resolver or root throws std::logic_error until Shutdown and Init. */
		void SetAssetFileResolver(Ref<IAssetFileResolver> resolver);

		/**
		 * @brief Sets the memory limit for the asset cache.
		 *
		 * @param sizeInBytes Maximum memory in bytes.
		 */
		void SetCacheSize(size_t sizeInBytes);

		/**
		 * @brief Sets the current graphics API for API-specific asset loading (e.g. Shaders).
		 *
		 * @param api The graphics API.
		 */
		void SetGraphicsAPI(RHI::GraphicsAPI api)
		{
			m_GraphicsAPI = api;
		}

		/**
		 * @brief Gets the current graphics API.
		 *
		 * @return RHI::GraphicsAPI The graphics API.
		 */
		RHI::GraphicsAPI GetGraphicsAPI() const
		{
			return m_GraphicsAPI;
		}

		/**
		 * @brief Callback function type for asset reload events.
		 *
		 * @param type The type of asset that was reloaded.
		 * @param id The UUID of the reloaded asset.
		 */
		using AssetReloadCallback = std::function<void(AssetType, UUID)>;
		using ReloadCallbackHandle = uint64_t;

		/**
		 * @brief Registers a callback to be notified when an asset is reloaded.
		 *
		 * @param callback The callback function.
		 */
		ReloadCallbackHandle AddReloadCallback(AssetReloadCallback callback);

		/** @brief Removes a previously registered reload callback. */
		bool RemoveReloadCallback(ReloadCallbackHandle handle);

		/** Run on the application thread between frames, after IO publication. */
		void DispatchReloadCallbacks();

		/**
		 * @brief Retrieves a handle to an asset, queuing it for load if necessary.
		 *
		 * @param type The type of asset to load.
		 * @param path The path to the asset file, relative to the asset root.
		 * @return AssetHandle The handle to the asset.
		 */
		AssetHandle GetAsset(AssetType type, const std::filesystem::path& path);

		/**
		 * @brief Retrieves the raw asset pointer from a handle.
		 *
		 * @tparam T The specific asset type (e.g., Texture, ShaderAsset).
		 * @param handle The asset handle.
		 * @return Ref<T> Pointer to the asset, or nullptr if invalid.
		 */
		template <typename T>
		Ref<T> GetResource(AssetHandle handle)
		{
			if (!handle.ID.IsValid())
				return nullptr;

			Ref<IAsset> asset = GetAssetFromCache(handle.ID);
			if (asset)
			{
				// Validate Magic Number
				if (asset->GetMagic() != handle.Magic)
				{
					// Handle is stale (refers to an old instance of the asset)
					return nullptr;
				}
				return std::dynamic_pointer_cast<T>(asset);
			}

			return nullptr;
		}

		/**
		 * @brief Checks if an asset with the given ID is currently loaded in memory.
		 *
		 * @param id The asset ID.
		 * @return true If the asset is loaded.
		 */
		bool IsAssetLoaded(UUID id);

		/** @brief Number of slow metadata/filesystem lookup passes, for performance instrumentation. */
		uint64_t GetMetadataFileAccessCount() const
		{
			return m_MetadataFileAccessCount.load();
		}

	private:
        void CollectResidency();
        PublicationReport PublishCandidates(PublicationBudget budget);
        size_t DispatchNotifications(std::chrono::microseconds budget);
        struct RetiredAllocation
        {
            std::weak_ptr<void> Owner;
            size_t Bytes;
        };
        struct CancelledUpload
        {
            Ref<IAsset> Asset;
            std::weak_ptr<UploadScheduler::Result> Result;
            size_t Bytes;
        };
        std::vector<CancelledUpload> m_Cancelled;
        std::vector<RetiredAllocation> m_Retired;
        // Hold room for pending CPU candidates during native submission. Their
        // actual bytes are already counted under Pending.
        size_t m_ReservedGPU = 0, m_ReservedCPU = 0;
        void Retire(const Ref<IAsset>& asset);
        size_t RetiringBytes();
        struct Record
        {
            uint64_t Generation, Revision, Boundary;
        };
        uint64_t m_Boundary = 0;
        size_t m_AdmissionCursor = 0;
        bool MakeRoom(UUID id, uint64_t priority, size_t bytes);
        AssetDependencies m_Dependencies;
        void ExpandDependencies(std::vector<Demand>& demands);
        bool PrepareBindings(const Ref<IAsset>& asset, std::vector<std::pair<Ref<Material>, MaterialBindings>>& changes);
        uint64_t m_NextCandidate = 1;
        uint64_t m_NextRevision = 1;
        std::unordered_map<UUID, Record> m_Revisions;
        struct LoadRequest;

		void OnAssetChange(const std::filesystem::path& path, FileAction action);
		bool EnqueueLoad(LoadRequest request, bool replace = false);
		bool IsCurrent(const Ref<LoadRequest>& request);
		std::optional<std::filesystem::path> ResolveFullPath(AssetType type, const std::filesystem::path& relativePath) const;
		using OwnedBytes = Vector<char>;
        using ReadCallback = std::function<bool(OwnedBytes)>;
        bool CanRetry(const LoadRequest& request) const;
        bool StartRead(const Ref<IAssetExecutor>& executor, const Ref<LoadRequest>& pending);
        bool ReadAsync(IAssetExecutor& executor, const Ref<LoadRequest>& request, ReadCallback callback);
        OwnedBytes Read(const Ref<LoadRequest>& request);
        bool ReserveDecode(const Ref<LoadRequest>& request, const OwnedBytes& data);
        Ref<IAsset> Decode(OwnedBytes data, const AssetMetadata& metadata);
		void Complete(const Ref<LoadRequest>& request, Ref<IAsset> asset);
		Ref<IAsset> GetAssetFromCache(UUID id);

	private:
		struct LoadRequest
		{
			AssetType Type;
			std::filesystem::path Path;
			UUID ID;
			uint32_t Magic;
            uint32_t Priority = 0;
            bool DemandOnly = false; // Protected by m_CacheMutex after admission.
            size_t Compressed = 0, Scratch = 0, Decoded = 0;
            // The reader signals contention. Complete releases all reservations
            // before making the request eligible for a later boundary.
            bool Deferred = false;
            size_t CompressedNeeded = 0, ScratchNeeded = 0, PendingNeeded = 0;
            uint64_t Sequence = 0, Generation = 0, Admitted = 0;

            // Age by one priority level per 120 publication boundaries. Keep
            // the caller's priority unchanged for query and decode scheduling.
            uint64_t EffectivePriority(uint64_t boundary) const
            {
                return Priority + (boundary - Admitted) / 120;
            }
		};

		std::filesystem::path m_RootDirectory;
		Ref<IAssetFileResolver> m_AssetFileResolver;
		RHI::GraphicsAPI m_GraphicsAPI = RHI::GraphicsAPI::None;

		std::atomic<bool> m_Initialized = false;
		std::atomic<uint64_t> m_MetadataFileAccessCount = 0;

		// Cache State
		struct Candidate
		{
			Ref<LoadRequest> Request;
			Ref<IAsset> Asset;
			size_t Bytes;
            uint64_t Sequence;
            ActivationSet Activation;
            bool Expanded = false;
            Ref<UploadScheduler::Result> Upload{};
            size_t ReservedGPU = 0;
		};

		std::deque<Candidate> m_Pending;
		size_t m_PendingBytes = 0;
        size_t m_Compressed = 0, m_Scratch = 0, m_Decoded = 0;
        size_t m_CompressedLimit = 128 * 1024 * 1024;
        size_t m_ScratchLimit = 512 * 1024 * 1024;
		size_t m_PendingLimit = 512 * 1024 * 1024;
        RHI::IGraphicsContext* m_UploadContext = nullptr; // Borrowed until shutdown.
        UploadScheduler m_Uploads;
        UploadReport m_LastUploads;
        std::unordered_map<AssetType, PrepareUpload> m_Uploaders;
		void DropPending(UUID id);
		void Notify(AssetType type, UUID id);
		std::mutex m_CacheMutex;
		LRUCache<UUID, Ref<IAsset>> m_AssetCache;
		std::unordered_map<UUID, Ref<LoadRequest>> m_LoadingAssets; // Protected by m_CacheMutex
		std::unordered_map<AssetType, Scope<AssetSerializer>> m_Serializers;

		Ref<IAssetExecutor> m_Executor; // Protected by m_CacheMutex

		struct Notification
		{
			AssetType Type;
			UUID ID;
			Vector<ReloadCallbackHandle> Subscribers;
		};

		std::deque<Notification> m_Notifications;
		std::mutex m_CallbackMutex;
		std::unordered_map<ReloadCallbackHandle, AssetReloadCallback> m_ReloadCallbacks;
		ReloadCallbackHandle m_NextReloadCallbackHandle = 1;

		Scope<FileSystemWatcher> m_FileWatcher;
	};
} // namespace Mixture

template<>
struct std::tuple_size<Mixture::AssetManager::MemoryUsage> : std::tuple_size<std::tuple<size_t, size_t>>
{
};

template<size_t I>
struct std::tuple_element<I, Mixture::AssetManager::MemoryUsage> : std::tuple_element<I, std::tuple<size_t, size_t>>
{
};
