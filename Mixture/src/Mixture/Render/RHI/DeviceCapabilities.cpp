#include "mxpch.hpp"
#include "Platform/Vulkan/Device.hpp"
#include "Mixture/Render/RHI/DeviceCapabilities.hpp"
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"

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
		return result;
	}
} // namespace Mixture::RHI
