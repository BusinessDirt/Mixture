#pragma once
#include <cstdint>
#include <optional>
#include <string>

// Windows GDI maps DeviceCapabilities to an ANSI or Unicode function.
// Keep the public return type identical regardless of header order.
#pragma push_macro("DeviceCapabilities")
#undef DeviceCapabilities

namespace Mixture::RHI
{
	class IGraphicsDevice;

	/** Snapshot of enabled behavior, not a list of advertised device extensions.
	 * Missing measurements and limits are represented by nullopt. */
	struct DeviceCapabilities
	{
		std::string Adapter;
		uint32_t ColorSamples = 1, DepthSamples = 1;
		bool MaterialIndexing = false, ColorImageReuse = false, FrameTimestamps = false, RayShadows = false;
		std::optional<uint32_t> MaxTexture2D, SampledImagesPerStage, GraphicsFamily, ComputeFamily, TransferFamily, PresentFamily;
		std::optional<uint64_t> AllocatedBytes, MaxBufferBytes;
		std::optional<uint32_t> DriverVersion;
	};

	/** Query on the graphics owner thread. Keeps the legacy device vtable intact.
	 * Samples describe RGBA8 UNORM and D32 float. Use ChooseSamples for other formats. */
	auto GetCapabilities(const IGraphicsDevice& device) -> DeviceCapabilities;
} // namespace Mixture::RHI

#pragma pop_macro("DeviceCapabilities")
