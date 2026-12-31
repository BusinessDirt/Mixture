#pragma once
#if defined(OPAL_PLATFORM_DARWIN)

/**
 * @file Context.hpp
 * @brief Metal implementation of the Graphics Context.
 */

#include "Mixture/Render/RHI/RHI.hpp"
#include "Platform/Metal/Definitions.hpp"
#include "Platform/Metal/Device.hpp"
#include "Platform/Metal/Swapchain.hpp"
#include "Platform/Metal/Command/CommandList.hpp"

#include <vector>
#include <optional>
#include <array>
#include <functional>

namespace Mixture::Metal
{
	class Context : public RHI::IGraphicsContext
	{
	public:
		Context(const ApplicationDescription& appDescription, void* windowHandle);
		~Context();

		RHI::GraphicsAPI GetAPI() const override
		{
			return RHI::GraphicsAPI::Metal;
		}

		/**
		 * @brief Gets the Metal Device implementation.
		 *
		 * @return RHI::IGraphicsDevice& The device.
		 */
		RHI::IGraphicsDevice& GetDevice() const override;

		/**
		 * @brief Handles window resize events.
		 *
		 * @param width New width.
		 * @param height New height.
		 */
		void OnResize(uint32_t width, uint32_t height) override;

		/**
		 * @brief Gets the swapchain width.
		 *
		 * @return uint32_t The width.
		 */
		uint32_t GetSwapchainWidth() const override;

		/**
		 * @brief Gets the swapchain height.
		 *
		 * @return uint32_t The height.
		 */
		uint32_t GetSwapchainHeight() const override;

		std::optional<uint32_t> CompletedFrameSlot() const override
		{
			if (!m_Recording)
				return std::nullopt;
			return m_CurrentFrame;
		}

		uint32_t GetCurrentFrameIndex() const override
		{
			return m_CurrentFrame;
		}

		double LastGpuMilliseconds() const override
		{
			return m_LastGpuMs;
		}

		Device& GetMetalDevice() const
		{
			return *m_Device;
		}

		Swapchain* GetSwapchain() const
		{
			return m_Swapchain.get();
		}

		/**
		 * @brief Gets the singleton context instance.
		 *
		 * @return Context& Reference to the context.
		 */
		static Context& Get();

        bool SupportsCompute(uint32_t queue) const override;
    private:
        RecordingGroup PrepareParallel(size_t count) override;
        RHI::QueueToken SubmitBatch(std::span<const RHI::CommandBatch> batches, std::span<const RHI::QueueToken> accepted) override;
        // newBuffer(bytes) and replaceRegion complete the host copy synchronously.
        bool HasPendingCopies() const override { return false; }
        bool SlotReady() override;
        void PrepareSlot() override;
        RHI::ITexture* AcquireImage() override;
        Scope<RHI::ICommandList> CreateList() override;
        RHI::QueueToken SubmitList(bool presenting) override;
        void PresentImage() override;
        void ReleaseFrame(bool presented) noexcept override;

		Ref<Device> m_Device;
		Scope<Swapchain> m_Swapchain;
		NS::SharedPtr<NS::AutoreleasePool> m_FramePool;
		NS::SharedPtr<MTL::CommandBuffer> m_Recording;
        using NativeBuffer = NS::SharedPtr<MTL::CommandBuffer>;
        Vector<NativeBuffer> m_Prefix;
        std::array<NativeBuffer, 2> m_FirstInFlight;
        std::array<NativeBuffer, 2> m_InFlight;
		uint32_t m_CaptureCountdown = 0;
		bool m_Capturing = false;
		double m_LastGpuMs = 0;
		uint32_t m_CurrentFrame = 0;
	};
} // namespace Mixture::Metal

#endif
