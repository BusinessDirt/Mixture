#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace Mixture::D3D12
{
	/** Windows owner-thread probe. The native HWND must outlive this object.
	 * Diagnostic clear and readback only. No general renderer capabilities are implied. */
	class Bootstrap
	{
	public:
		Bootstrap(void* window, uint32_t width, uint32_t height, bool warp, bool debug);
		~Bootstrap();
		void Resize(uint32_t width, uint32_t height);
		bool PresentClear(const std::array<float, 4>& color);
		std::array<uint8_t, 4> ReadPixel();
		uint64_t LastFence() const;
		std::wstring Adapter() const;
		unsigned DebugErrors() const;

	private:
		struct State;
		std::unique_ptr<State> m_State;
	};
} // namespace Mixture::D3D12
