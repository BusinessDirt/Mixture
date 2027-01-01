#pragma once
#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include <vector>

namespace Mixture
{
	class MeshAsset;

	/** Small-mesh visibility reference for Vulkan without hardware ray queries.
	 * Owner thread only. The borrowed context must outlive this object.
	 * Render synchronously returns one occlusion byte per receiver pixel. */
	class DirectionalShadow
	{
	public:
		explicit DirectionalShadow(RHI::IGraphicsContext& context);
		auto Render(const MeshAsset& mesh, uint32_t width, uint32_t height, float translationX) -> std::vector<uint8_t>;

	private:
		RHI::IGraphicsContext& m_Context;
		Ref<RHI::IPipeline> m_Pipeline;
	};
} // namespace Mixture
