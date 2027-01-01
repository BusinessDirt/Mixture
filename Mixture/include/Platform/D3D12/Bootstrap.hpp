#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace Mixture
{
	class MeshAsset;
	struct ShaderCompileResult;
} // namespace Mixture

namespace Mixture::D3D12
{
	/** Windows owner-thread probe. The native HWND must outlive this object.
	 * Diagnostic clear, indexed draw and center readback. No general renderer capabilities are implied. */
	class Bootstrap
	{
	public:
		Bootstrap(void* window, uint32_t width, uint32_t height, bool warp, bool debug);
		~Bootstrap();
		void Resize(uint32_t width, uint32_t height);
		/** Copy geometry and build a replacement PSO. Failure preserves the previous draw. */
		void SetMesh(const MeshAsset& mesh, const ShaderCompileResult& vertex, const ShaderCompileResult& fragment);
		/** Draw the current indexed mesh over black. Returns false when suspended or occluded. */
		bool PresentMesh(const std::array<float, 4>& tint);
		bool PresentClear(const std::array<float, 4>& color);
		std::array<uint8_t, 4> ReadPixel();
		uint64_t LastFence() const;
		std::wstring Adapter() const;
		unsigned DebugErrors() const;

	private:
		bool Present(const std::array<float, 4>& color, const std::array<float, 4>* tint);
		struct State;
		std::unique_ptr<State> m_State;
	};
} // namespace Mixture::D3D12
