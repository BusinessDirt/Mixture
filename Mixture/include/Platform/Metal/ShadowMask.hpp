#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace Mixture
{
	class MeshAsset;

	namespace Metal
	{
		class Device;

		struct ShadowFrame
		{
			std::vector<uint8_t> Pixels;
			bool Traced = false;
			double GpuMs = 0;
			uint64_t Bytes = 0;
		};

		/** Owner-thread orthographic shadow prototype. Copies geometry at construction.
		 * Device must outlive the mask. Render waits for the GPU and returns owned R8
		 * occlusion bytes. Unsupported devices use the indexed raster path. */
		class ShadowMask
		{
		public:
			ShadowMask(Device& device, const MeshAsset& mesh, uint32_t width, uint32_t height);
			~ShadowMask();
			ShadowFrame Render(float translationX, bool requestRays);

		private:
			struct State;
			std::unique_ptr<State> m_State;
		};
	} // namespace Metal
} // namespace Mixture
