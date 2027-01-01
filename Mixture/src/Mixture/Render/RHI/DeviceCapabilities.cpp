#include "mxpch.hpp"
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
		return result;
	}
} // namespace Mixture::RHI
