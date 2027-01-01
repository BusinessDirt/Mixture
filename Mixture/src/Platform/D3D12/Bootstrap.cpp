#include "mxpch.hpp"
#include "Platform/D3D12/Bootstrap.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace Mixture::D3D12
{
	using Microsoft::WRL::ComPtr;

	namespace
	{
		void Check(HRESULT result, const char* operation)
		{
			if (FAILED(result))
				throw std::runtime_error(std::string(operation) + " failed with HRESULT " + std::to_string(static_cast<uint32_t>(result)));
		}

		struct Event
		{
			HANDLE Handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);

			~Event()
			{
				if (Handle)
					CloseHandle(Handle);
			}
		};

		struct IndexedMesh
		{
			ComPtr<ID3D12RootSignature> Root;
			ComPtr<ID3D12PipelineState> Pipeline;
			ComPtr<ID3D12Resource> Geometry;
			D3D12_VERTEX_BUFFER_VIEW Vertices{};
			D3D12_INDEX_BUFFER_VIEW Indices{};
		};

		constexpr UINT Slots = 2;
		constexpr auto Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	} // namespace

	struct Bootstrap::State
	{
		ComPtr<IDXGIFactory4> Factory;
		ComPtr<IDXGIAdapter1> Adapter;
		ComPtr<ID3D12Device> Device;
		ComPtr<ID3D12InfoQueue> Info;
		ComPtr<ID3D12CommandQueue> Queue;
		ComPtr<IDXGISwapChain3> Swap;
		ComPtr<ID3D12DescriptorHeap> Heap;
		ComPtr<ID3D12Fence> Fence;
		Event Ready;

		std::shared_ptr<IndexedMesh> Mesh;

		struct Frame
		{
			ComPtr<ID3D12Resource> Color;
			ComPtr<ID3D12CommandAllocator> Allocator;
			ComPtr<ID3D12GraphicsCommandList> List;
			D3D12_CPU_DESCRIPTOR_HANDLE Target{};
			// Hold both pipeline and geometry until the slot fence completes.
			std::shared_ptr<IndexedMesh> InFlight;
			uint64_t Value = 0;
		};

		std::array<Frame, Slots> Frames{};
		ComPtr<ID3D12Resource> Readback;
		uint64_t Submitted = 0;
		bool Suspended = false, Failed = false;

		void Wait(uint64_t value)
		{
			const auto done = Fence->GetCompletedValue();
			if (done == UINT64_MAX)
				throw std::runtime_error("D3D12 device removed");
			if (done >= value)
				return;
			Check(Fence->SetEventOnCompletion(value, Ready.Handle), "SetEventOnCompletion");
			if (WaitForSingleObject(Ready.Handle, 5000) != WAIT_OBJECT_0)
				throw std::runtime_error("D3D12 frame wait failed or timed out");
			const auto current = Fence->GetCompletedValue();
			if (current == UINT64_MAX || current < value)
				throw std::runtime_error("D3D12 fence did not complete");
		}

		void Attach()
		{
			const auto increment = Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
			auto handle = Heap->GetCPUDescriptorHandleForHeapStart();
			for (UINT i = 0; i < Slots; ++i)
			{
				auto& frame = Frames[i];
				Check(Swap->GetBuffer(i, IID_PPV_ARGS(&frame.Color)), "GetBuffer");
				Device->CreateRenderTargetView(frame.Color.Get(), nullptr, handle);
				frame.Target = handle;
				handle.ptr += increment;
			}
		}

		~State()
		{
			if (Fence && Submitted)
			{
				try
				{
					Wait(Submitted);
				}
				catch (const std::exception& e)
				{
					OutputDebugStringA(e.what());
				}
			}
		}
	};

	Bootstrap::Bootstrap(void* window, uint32_t width, uint32_t height, bool warp, bool debug) : m_State(std::make_unique<State>())
	{
		auto& s = *m_State;
		if (!window || !width || !height || !s.Ready.Handle)
			throw std::invalid_argument("D3D12 requires a window, nonzero client extent and event");
		if (debug)
		{
			ComPtr<ID3D12Debug> layer;
			Check(D3D12GetDebugInterface(IID_PPV_ARGS(&layer)), "D3D12 debug layer");
			layer->EnableDebugLayer();
		}
		Check(CreateDXGIFactory2(debug ? DXGI_CREATE_FACTORY_DEBUG : 0, IID_PPV_ARGS(&s.Factory)), "CreateDXGIFactory2");
		if (warp)
			Check(s.Factory->EnumWarpAdapter(IID_PPV_ARGS(&s.Adapter)), "WARP");
		else
		{
			for (UINT i = 0;; ++i)
			{
				ComPtr<IDXGIAdapter1> adapter;
				const auto hr = s.Factory->EnumAdapters1(i, &adapter);
				if (hr == DXGI_ERROR_NOT_FOUND)
					break;
				Check(hr, "EnumAdapters1");
				DXGI_ADAPTER_DESC1 desc{};
				Check(adapter->GetDesc1(&desc), "GetDesc1");
				if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr)))
				{
					s.Adapter = adapter;
					break;
				}
			}
		}
		if (!s.Adapter)
			throw std::runtime_error("No D3D12 hardware adapter");
		Check(D3D12CreateDevice(s.Adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&s.Device)), "D3D12CreateDevice");
		if (debug)
			Check(s.Device.As(&s.Info), "ID3D12InfoQueue");
		D3D12_COMMAND_QUEUE_DESC queue{};
		queue.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		Check(s.Device->CreateCommandQueue(&queue, IID_PPV_ARGS(&s.Queue)), "CreateCommandQueue");
		Check(s.Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&s.Fence)), "CreateFence");
		DXGI_SWAP_CHAIN_DESC1 desc{};
		desc.Width = width;
		desc.Height = height;
		desc.Format = Format;
		desc.BufferCount = Slots;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		ComPtr<IDXGISwapChain1> swap;
		Check(s.Factory->CreateSwapChainForHwnd(s.Queue.Get(), static_cast<HWND>(window), &desc, nullptr, nullptr, &swap), "CreateSwapChainForHwnd");
		Check(swap.As(&s.Swap), "IDXGISwapChain3");
		D3D12_DESCRIPTOR_HEAP_DESC heap{};
		heap.NumDescriptors = Slots;
		heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		Check(s.Device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&s.Heap)), "CreateDescriptorHeap");
		for (auto& frame : s.Frames)
		{
			Check(s.Device->CreateCommandAllocator(queue.Type, IID_PPV_ARGS(&frame.Allocator)), "CreateCommandAllocator");
			Check(s.Device->CreateCommandList(0, queue.Type, frame.Allocator.Get(), nullptr, IID_PPV_ARGS(&frame.List)), "CreateCommandList");
			Check(frame.List->Close(), "Close");
		}
		D3D12_HEAP_PROPERTIES props{};
		props.Type = D3D12_HEAP_TYPE_READBACK;
		D3D12_RESOURCE_DESC read{};
		read.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		read.Width = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
		read.Height = 1;
		read.DepthOrArraySize = 1;
		read.MipLevels = 1;
		read.SampleDesc.Count = 1;
		read.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		Check(s.Device->CreateCommittedResource(&props, D3D12_HEAP_FLAG_NONE, &read, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&s.Readback)), "Readback allocation");
		s.Attach();
	}

	Bootstrap::~Bootstrap() = default;

	void Bootstrap::Resize(uint32_t width, uint32_t height)
	{
		auto& s = *m_State;
		s.Suspended = true;
		if (!width || !height)
			return;
		s.Wait(s.Submitted);
		for (auto& frame : s.Frames)
			frame.Color.Reset();
		Check(s.Swap->ResizeBuffers(Slots, width, height, Format, 0), "ResizeBuffers");
		s.Attach();
		s.Suspended = false;
	}

	void Bootstrap::SetMesh(const MeshAsset& mesh, const ShaderCompileResult& vertex, const ShaderCompileResult& fragment)
	{
		auto& s = *m_State;
		auto vertices = mesh.VertexData();
		auto indices = mesh.IndexData();
		if (vertices.empty() || indices.empty() || indices.size() % 3 || vertices.size_bytes() > UINT_MAX || indices.size_bytes() > UINT_MAX ||
			std::ranges::any_of(indices, [&](uint32_t index)
								{ return index >= vertices.size(); }))
			throw std::invalid_argument("D3D12 requires indexed triangles with valid vertex references");
		const auto& buffers = fragment.Reflection.UniformBuffers;
		if (!vertex.Succeeded() || !fragment.Succeeded() || buffers.size() != 1 || buffers.front().Size != 16 || buffers.front().Name != "tint")
			throw std::invalid_argument("Expected DXIL stages with a single float4 tint buffer");
		auto draw = std::make_shared<IndexedMesh>();
		const auto& binding = buffers.front();
		D3D12_ROOT_PARAMETER root{};
		root.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		root.Constants = {binding.Binding, binding.Set, 4};
		root.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
		D3D12_ROOT_SIGNATURE_DESC signature{};
		signature.NumParameters = 1;
		signature.pParameters = &root;
		signature.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
		ComPtr<ID3DBlob> blob, errors;
		Check(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors), "Serialize mesh root signature");
		Check(s.Device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&draw->Root)), "Create mesh root signature");
		const D3D12_INPUT_ELEMENT_DESC input{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(MeshAsset::Vertex, Position), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0};
		D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
		desc.pRootSignature = draw->Root.Get();
		desc.InputLayout = {&input, 1};
		desc.VS = {vertex.Bytecode.data(), vertex.Bytecode.size()};
		desc.PS = {fragment.Bytecode.data(), fragment.Bytecode.size()};
		desc.SampleMask = UINT_MAX;
		desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
		desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		desc.RasterizerState.DepthClipEnable = TRUE;
		desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
		desc.DepthStencilState.FrontFace = desc.DepthStencilState.BackFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
		auto& blend = desc.BlendState.RenderTarget[0];
		blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
		blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ZERO;
		blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
		blend.LogicOp = D3D12_LOGIC_OP_NOOP;
		blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		desc.NumRenderTargets = 1;
		desc.RTVFormats[0] = Format;
		desc.SampleDesc.Count = 1;
		Check(s.Device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&draw->Pipeline)), "Create indexed mesh PSO");

		D3D12_HEAP_PROPERTIES heap{};
		heap.Type = D3D12_HEAP_TYPE_UPLOAD;
		D3D12_RESOURCE_DESC buffer{};
		buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		buffer.Width = static_cast<UINT64>(vertices.size_bytes()) + indices.size_bytes();
		buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
		buffer.SampleDesc.Count = 1;
		buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		Check(s.Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&draw->Geometry)), "Upload indexed mesh");
		void* mapped = nullptr;
		const D3D12_RANGE empty{0, 0};
		Check(draw->Geometry->Map(0, &empty, &mapped), "Map indexed mesh");
		std::memcpy(mapped, vertices.data(), vertices.size_bytes());
		std::memcpy(static_cast<std::byte*>(mapped) + vertices.size_bytes(), indices.data(), indices.size_bytes());
		draw->Geometry->Unmap(0, nullptr);
		auto base = draw->Geometry->GetGPUVirtualAddress();
		draw->Vertices = {base, static_cast<UINT>(vertices.size_bytes()), sizeof(MeshAsset::Vertex)};
		draw->Indices = {base + vertices.size_bytes(), static_cast<UINT>(indices.size_bytes()), DXGI_FORMAT_R32_UINT};
		s.Mesh = std::move(draw);
	}

	bool Bootstrap::PresentMesh(const std::array<float, 4>& tint)
	{
		if (!m_State->Mesh)
			throw std::logic_error("SetMesh must succeed before PresentMesh");
		return Present({0, 0, 0, 1}, &tint);
	}

	bool Bootstrap::PresentClear(const std::array<float, 4>& color)
	{
		return Present(color, nullptr);
	}

	bool Bootstrap::Present(const std::array<float, 4>& color, const std::array<float, 4>* tint)
	{
		auto& s = *m_State;
		if (s.Suspended)
			return false;
		if (s.Failed)
			throw std::runtime_error("D3D12 bootstrap must be recreated");
		s.Failed = true;
		auto& frame = s.Frames.at(s.Swap->GetCurrentBackBufferIndex());
		s.Wait(frame.Value);
		Check(frame.Allocator->Reset(), "Reset allocator");
		Check(frame.List->Reset(frame.Allocator.Get(), nullptr), "Reset list");
		auto transition = [&](D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
		{
			D3D12_RESOURCE_BARRIER barrier{};
			barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			barrier.Transition = {frame.Color.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
			frame.List->ResourceBarrier(1, &barrier);
		};
		transition(D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
		frame.List->ClearRenderTargetView(frame.Target, color.data(), 0, nullptr);
		const auto size = frame.Color->GetDesc();
		const auto width = static_cast<UINT>(size.Width);
		const auto height = size.Height;
		frame.InFlight = tint ? s.Mesh : nullptr;
		if (tint)
		{
			const auto& draw = *frame.InFlight;
			D3D12_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
			D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
			frame.List->RSSetViewports(1, &viewport);
			frame.List->RSSetScissorRects(1, &scissor);
			frame.List->OMSetRenderTargets(1, &frame.Target, FALSE, nullptr);
			frame.List->SetGraphicsRootSignature(draw.Root.Get());
			frame.List->SetPipelineState(draw.Pipeline.Get());
			frame.List->SetGraphicsRoot32BitConstants(0, 4, tint->data(), 0);
			frame.List->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			frame.List->IASetVertexBuffers(0, 1, &draw.Vertices);
			frame.List->IASetIndexBuffer(&draw.Indices);
			frame.List->DrawIndexedInstanced(draw.Indices.SizeInBytes / 4, 1, 0, 0, 0);
		}
		transition(D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
		D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
		dst.pResource = s.Readback.Get();
		dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		dst.PlacedFootprint.Footprint = {Format, 1, 1, 1, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
		src.pResource = frame.Color.Get();
		src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		const D3D12_BOX box{width / 2, height / 2, 0, width / 2 + 1, height / 2 + 1, 1};
		frame.List->CopyTextureRegion(&dst, 0, 0, 0, &src, &box);
		transition(D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
		Check(frame.List->Close(), "Close list");
		ID3D12CommandList* lists[] = {frame.List.Get()};
		s.Queue->ExecuteCommandLists(1, lists);
		const auto present = s.Swap->Present(1, 0);
		Check(s.Queue->Signal(s.Fence.Get(), s.Submitted + 1), "Signal");
		frame.Value = ++s.Submitted;
		Check(present, "Present");
		s.Failed = false;
		return present != DXGI_STATUS_OCCLUDED;
	}

	std::array<uint8_t, 4> Bootstrap::ReadPixel()
	{
		auto& s = *m_State;
		if (!s.Submitted || s.Failed)
			throw std::logic_error("No successful D3D12 submission");
		s.Wait(s.Submitted);
		std::array<uint8_t, 4> pixel{};
		const D3D12_RANGE range{0, 4}, written{0, 0};
		void* data = nullptr;
		Check(s.Readback->Map(0, &range, &data), "Readback map");
		std::memcpy(pixel.data(), data, pixel.size());
		s.Readback->Unmap(0, &written);
		return pixel;
	}

	uint64_t Bootstrap::LastFence() const
	{
		return m_State->Submitted;
	}

	std::wstring Bootstrap::Adapter() const
	{
		DXGI_ADAPTER_DESC1 desc{};
		Check(m_State->Adapter->GetDesc1(&desc), "Adapter description");
		return desc.Description;
	}

	unsigned Bootstrap::DebugErrors() const
	{
		auto& info = m_State->Info;
		if (!info)
			throw std::logic_error("D3D12 debug layer disabled");
		unsigned count = 0;
		const auto messages = info->GetNumStoredMessagesAllowedByRetrievalFilter();
		for (UINT64 i = 0; i < messages; ++i)
		{
			SIZE_T size = 0;
			Check(info->GetMessage(i, nullptr, &size), "Debug message length");
			std::vector<unsigned char> bytes(size);
			auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
			Check(info->GetMessage(i, message, &size), "Debug message");
			if (message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR)
			{
				OutputDebugStringA(message->pDescription);
				++count;
			}
		}
		return count;
	}
} // namespace Mixture::D3D12
