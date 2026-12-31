#pragma once

/**
 * @file IGraphicsContext.hpp
 * @brief Interface for the graphics context.
 */

#include "Mixture/Core/Base.hpp"
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"
#include "Mixture/Render/RHI/ICommandList.hpp"

namespace Mixture
{
	struct ApplicationDescription;
    class FrameCoordinator;
}

namespace Mixture::RHI
{
	/**
	 * @brief Enum representing supported graphics APIs.
	 */
	enum class GraphicsAPI : uint8_t
	{
		None = 0,
		Vulkan,
		D3D12,
		Metal
	};

    class IGraphicsContext;

    /** Exclusive application-thread reservation, borrowed from a longer-lived context.
     * Offscreen recording consumes it. Dropping an unused reservation abandons it.
     */
    class SlotLease
    {
    public:
        SlotLease(const SlotLease&) = delete;
        SlotLease& operator=(const SlotLease&) = delete;
        SlotLease(SlotLease&& other) noexcept;
        SlotLease& operator=(SlotLease&& other) noexcept;
        ~SlotLease();
        explicit operator bool() const noexcept { return m_Owner != nullptr; }

    private:
        friend class IGraphicsContext;
        explicit SlotLease(IGraphicsContext& owner) noexcept;
        IGraphicsContext* m_Owner = nullptr;
    };

    /**
     * Exclusive application-thread lease on a drawable. Dropping the lease without
     * presenting abandons this frame. The context must outlive the lease and list.
     */
    class FrameLease
    {
    public:
        FrameLease(const FrameLease&) = delete;
        FrameLease& operator=(const FrameLease&) = delete;
        FrameLease(FrameLease&& other) noexcept;
        FrameLease& operator=(FrameLease&& other) noexcept;
        ~FrameLease();

        /** Borrowed until presentation or abandonment. Empty after a move. */
        ITexture* Image() const { return m_Image; }

    private:
        friend class IGraphicsContext;
        FrameLease(IGraphicsContext& owner, ITexture& image) noexcept;
        IGraphicsContext* m_Owner = nullptr;
        ITexture* m_Image = nullptr;
    };

	/**
	 * @brief Interface for the graphics context.
	 *
	 * Handles initialization of the graphics API and creation of the device.
	 * User-interface framework lifecycle and rendering are application-owned
	 * concerns and intentionally do not form part of this contract.
     *
     * @note Frame API migration (source breaking): replace BeginFrame() with
     * Acquire() and keep the lease alive. Replace EndFrame() with Submit()
     * on the ended list followed by Present() on the moved lease. See
     * Mixture/THREADING.md for the complete frame sequence.
	 */
	class IGraphicsContext
	{
	public:
		/**
		 * @brief Constructor.
		 *
		 */
		IGraphicsContext() = default;
		virtual ~IGraphicsContext() = default;

        /** CPU time in native submission and frame-slot wait, excluding presentation and acquisition. */
        double SubmissionMilliseconds() const { return m_SubmissionMs; }
        double FrameWaitMilliseconds() const { return m_FrameWaitMs; }

		/**
		 * @brief Gets the current graphics API.
		 *
		 * @return GraphicsAPI The active API.
		 */
		virtual GraphicsAPI GetAPI() const = 0;

		/**
		 * @brief Gets the graphics device.
		 *
		 * @return Ref<IGraphicsDevice> Reference to the device.
		 */
		virtual IGraphicsDevice& GetDevice() const = 0;

		/**
		 * @brief Called when the window is resized.
		 *
		 * @param width The new width.
		 * @param height The new height.
		 */
		virtual void OnResize(uint32_t width, uint32_t height) = 0;

        /** Consume this context's live reservation. Empty on a skipped drawable. */
        std::optional<FrameLease> Acquire(SlotLease&& slot);

        /** Acquire a drawable on the application thread. Empty when unavailable. */
        std::optional<FrameLease> Acquire();

        /**
         * Begin a single submission on the application thread. Without a lease
         * this waits for a free frame slot but never acquires a drawable.
         * Dropping the list before submission abandons the frame and its lease.
         */
        Scope<ICommandList> GetCommandBuffer();

        /**
         * Record disjoint graphics pass ranges on isolated lists. The application
         * thread joins every worker before appending in lane order. Returns false
         * for serial fallback. Worker exceptions abandon the unsubmitted frame.
         */
        bool RecordParallel(ICommandList& primary, size_t passes,
                            const std::function<void(ICommandList&, size_t, size_t)>& record);

        /** Pin resources for the active primary list on the application thread.
         * Calls append so independent graphs can share a recording. A completed
         * slot wait or an abandoned recording releases the pins.
         */
        void RetainRecording(ICommandList& commands, Vector<Ref<void>> resources);

        /** Submit this context's ended list once. Throws on failure. */
        QueueToken Submit(ICommandList& commands);

        /** Submit pending immutable uploads before resolving persistent batch imports.
         * Backends with CPU-visible initialization need no queue work.
         */
        virtual void FlushUploads() {}

        /** Application-thread recording state that a GPU completion cannot unblock. */
        bool UploadConflict() const { return m_Lease || m_List || m_Batching || m_Submitted; }

        /** Application-thread probe. Never waits for a frame slot or acquires a drawable. */
        bool CanSubmitUploads();

        /** Submit prepared copies before acquisition. Returns zero for synchronous host writes.
         * Call only after a successful probe. Throws on submission failure.
         */
        QueueToken SubmitPendingUploads();

        /** Flush pending uploads for graph batches without consuming the live drawable. */
        virtual QueueToken FlushFrameUploads() { return {}; }

        /** Borrow the current drawable while recording on the application thread. */
        ITexture* Drawable() const { return m_Lease ? m_Lease->Image() : nullptr; }

        /** Physical queue IDs valid for this device, with aliases collapsed. */
        virtual QueueMapping Queues() const { return {}; }
        virtual bool SupportsCompute(uint32_t) const { return false; }

        /**
         * Record and submit ordered batches (optionally under the active drawable lease) on the application thread.
         * Keep resources until the slot drains, including on partial failure.
         * A rejection throws and no later batch is recorded or submitted.
         */
        Vector<QueueToken> Submit(std::span<const CommandBatch> batches, Vector<Ref<void>> retained,
                                  bool presenting = false);

        /** Consume a submitted lease on the application thread. */
        void Present(FrameLease&& frame);

		/**
		 * @brief Gets the current width of the swapchain.
		 *
		 * @return uint32_t The width.
		 */
		virtual uint32_t GetSwapchainWidth() const = 0;

		/**
		 * @brief Gets the current height of the swapchain.
		 *
		 * @return uint32_t The height.
		 */
		virtual uint32_t GetSwapchainHeight() const = 0;

		/**
		 * @brief Gets the synchronized frame slot currently being recorded.
		 *
		 * Resource caches may retire objects associated with this slot because
		 * the context has waited for its previous GPU submission to complete.
		 */
		virtual uint32_t GetCurrentFrameIndex() const = 0;

		/** Only available between a successful slot wait and submission. */
		virtual std::optional<uint32_t> CompletedFrameSlot() const
		{
			return std::nullopt;
		}

		/** Duration of a completed GPU submission, or zero when unavailable. */
		virtual double LastGpuMilliseconds() const
		{
			return 0;
		}

		/**
		 * @brief Factory method to create a graphics context.
		 *
		 * @param appDescription Description of the application.
		 * @return Scope<IGraphicsContext> The created context.
		 */
		static Scope<IGraphicsContext> Create(const ApplicationDescription& appDescription, void* windowHandle);
    protected:
        using RecordCommands = std::function<void(ICommandList&)>;
        struct RecordingGroup
        {
            // Record is concurrent for different lanes. Append runs once after all lanes finish.
            std::function<void(size_t, const RecordCommands&)> Record;
            std::function<void()> Append;
        };
        /** Allocate one native recording per lane on the application thread.
         * Returning an empty group opts out without modifying the primary list.
         */
        virtual RecordingGroup PrepareParallel(size_t) { return {}; }
        ICommandList& PrimaryList() const { return *m_List; }

        /** Accepted tokens are indexed by the recording order of the producers. */
        virtual QueueToken SubmitBatch(std::span<const CommandBatch>, std::span<const QueueToken>)
        {
            throw std::logic_error("Backend does not support batch submission");
        }

        /** Probe every queue before allowing storage reset. Throws on device loss. */
        virtual bool HasPendingCopies() const { return false; }
        virtual QueueToken SubmitCopies() { return {}; }
        virtual bool SlotReady() { return true; }
        virtual void PrepareSlot() = 0;
        virtual ITexture* AcquireImage() = 0;
        virtual Scope<ICommandList> CreateList() = 0;
        virtual QueueToken SubmitList(bool presenting) = 0;
        virtual void PresentImage() = 0;
        virtual void ReleaseFrame(bool presented) noexcept = 0;
        /** Call after draining work and before destroying the backend device. */
        void ClearSlotResources() noexcept { m_SlotResources.clear(); }
        bool HasLease() const { return m_Lease != nullptr; }
        bool WasSubmitted() const { return m_Submitted; }

        double m_SubmissionMs = 0;
        double m_FrameWaitMs = 0;

    private:
        friend class FrameLease;
        friend class SlotLease;
        friend class Mixture::FrameCoordinator;
        std::optional<SlotLease> TryAdmit();
        SlotLease WaitForSlot();
        void BeginOffscreen();
        void ConsumeSlot() noexcept;
        SlotLease* m_Slot = nullptr;
        friend class ICommandList;
        enum class ReleaseReason { Normal, Presented, SubmissionFailed };
        void Release(ReleaseReason reason = ReleaseReason::Normal) noexcept;

        bool m_Batching = false;
        std::map<uint32_t, Vector<Ref<void>>> m_SlotResources;
        FrameLease* m_Lease = nullptr;
        ICommandList* m_List = nullptr;
        bool m_Submitted = false;
	};
} // namespace Mixture::RHI
