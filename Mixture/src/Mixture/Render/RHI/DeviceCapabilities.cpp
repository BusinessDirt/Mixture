#include "mxpch.hpp"
#if defined(OPAL_PLATFORM_DARWIN)
#include "Platform/Metal/Device.hpp"
#endif
#include "Platform/Vulkan/Device.hpp"
#include "Mixture/Render/RHI/DeviceCapabilities.hpp"
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"

// Vulkan headers can import the Windows GDI macro in this translation unit.
#undef DeviceCapabilities

namespace Mixture::RHI
{
	auto GetCapabilities(const IGraphicsDevice& device) -> DeviceCapabilities
	{
		DeviceCapabilities result;
		result.ColorSamples = device.AttachmentSamples(Format::R8G8B8A8_UNORM);
		result.DepthSamples = device.AttachmentSamples(Format::D32_FLOAT);
		result.MaterialIndexing = device.SupportsMaterialIndexing();
		result.ColorImageReuse = device.SupportsColorImageReuse();
		if (const auto* vk = dynamic_cast<const Vulkan::Device*>(&device))
		{
			const auto& physical = vk->GetPhysicalDevice();
			const auto props = physical.GetProperties();
			const auto queues = physical.GetQueueFamilies();
			result.Adapter = props.deviceName.data();
			result.DriverVersion = props.driverVersion;
			result.MaxTexture2D = props.limits.maxImageDimension2D;
			result.SampledImagesPerStage = props.limits.maxPerStageDescriptorSampledImages;
			result.GraphicsFamily = queues.Graphics;
			result.PresentFamily = queues.Present;
			result.TransferFamily = queues.Transfer;
			result.ComputeFamily = queues.Compute;
			VmaTotalStatistics stats{};
			vmaCalculateStatistics(vk->GetAllocator(), &stats);
			result.AllocatedBytes = stats.total.statistics.allocationBytes;
		}
#if defined(OPAL_PLATFORM_DARWIN)
		if (const auto* metal = dynamic_cast<const Metal::Device*>(&device))
		{
			if (auto* handle = metal->GetHandle())
			{
				result.Adapter = handle->name()->utf8String();
				result.MaxBufferBytes = handle->maxBufferLength();
				result.AllocatedBytes = handle->currentAllocatedSize();
				result.FrameTimestamps = true;
			}
		}
#endif
		return result;
	}
} // namespace Mixture::RHI
