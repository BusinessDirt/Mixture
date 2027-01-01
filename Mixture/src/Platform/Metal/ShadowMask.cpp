#include "mxpch.hpp"
#include "Platform/Metal/ShadowMask.hpp"
#include "Platform/Metal/Device.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <array>
#include <stdexcept>

namespace Mixture::Metal
{
	namespace
	{
		constexpr auto RasterSource = R"metal(
#include <metal_stdlib>
using namespace metal;
vertex float4 project(uint id [[vertex_id]],device const packed_float3* positions [[buffer(0)]], constant float& x [[buffer(1)]]) {
    float3 p=positions[id];
    return float4(p.xy*float2(.45,.8)+float2(x,0),.5,1);
}
fragment float occlusion() {return 1.f;}
)metal";
		constexpr auto RaySource = R"metal(
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace raytracing;
kernel void shadow(instance_acceleration_structure scene [[buffer(0)]],texture2d<float,access::write> mask [[texture(0)]],uint2 pixel [[thread_position_in_grid]]) {
    float2 uv=(float2(pixel)+.5f)/float2(mask.get_width(),mask.get_height());
    ray r;
    r.origin=float3(uv.x*2-1,1-uv.y*2,1);
    r.direction=float3(0,0,-1);
    r.min_distance=.001f;
    r.max_distance=2;
    intersector<triangle_data,instancing> query;
    query.accept_any_intersection(true);
    auto hit=query.intersect(r,scene,0xff);
    mask.write(float4(hit.type==intersection_type::none?0.f:1.f),pixel);
}
)metal";

		auto String(const char* value)
		{
			return NS::String::string(value, NS::UTF8StringEncoding);
		}

		void Check(bool ok, const char* reason, NS::Error* error = nullptr)
		{
			if (!ok)
				throw std::runtime_error(error ? error->localizedDescription()->utf8String() : reason);
		}
	} // namespace

	struct ShadowMask::State
	{
		MTL::Device* Gpu;
		MTL::CommandQueue* Queue;
		NS::SharedPtr<MTL::Texture> Target;
		NS::SharedPtr<MTL::Buffer> Positions, Indices, Instances, Scratch;
		NS::SharedPtr<MTL::RenderPipelineState> Raster;
		NS::SharedPtr<MTL::ComputePipelineState> Trace;
		NS::SharedPtr<MTL::AccelerationStructure> Bottom, Top;
		NS::UInteger Count;
		bool Built = false;

		auto Function(const char* source, const char* name) const
		{
			NS::Error* error = nullptr;
			auto library = NS::TransferPtr(Gpu->newLibrary(String(source), nullptr, &error));
			Check(library.get() != nullptr, "Compile shadow library", error);
			auto function = NS::TransferPtr(library->newFunction(String(name)));
			Check(function.get() != nullptr, "Missing shadow function");
			return function;
		}

		void Draw(MTL::CommandBuffer* command, float x)
		{
			auto pass = MTL::RenderPassDescriptor::renderPassDescriptor();
			auto attachment = pass->colorAttachments()->object(0);
			attachment->setTexture(Target.get());
			attachment->setLoadAction(MTL::LoadActionClear);
			attachment->setClearColor(MTL::ClearColor::Make(0, 0, 0, 0));
			attachment->setStoreAction(MTL::StoreActionStore);
			auto encoder = command->renderCommandEncoder(pass);
			Check(encoder != nullptr, "Create shadow render encoder");
			encoder->setRenderPipelineState(Raster.get());
			encoder->setVertexBuffer(Positions.get(), 0, 0);
			encoder->setVertexBytes(&x, sizeof(x), 1);
			encoder->drawIndexedPrimitives(MTL::PrimitiveTypeTriangle, Count, MTL::IndexTypeUInt32, Indices.get(), 0);
			encoder->endEncoding();
		}

		void Cast(MTL::CommandBuffer* command, float x)
		{
			auto geometry = MTL::AccelerationStructureTriangleGeometryDescriptor::descriptor();
			geometry->setVertexBuffer(Positions.get());
			geometry->setVertexStride(12);
			geometry->setVertexFormat(MTL::AttributeFormatFloat3);
			geometry->setIndexBuffer(Indices.get());
			geometry->setIndexType(MTL::IndexTypeUInt32);
			geometry->setTriangleCount(Count / 3);
			geometry->setOpaque(true);
			auto mesh = MTL::PrimitiveAccelerationStructureDescriptor::descriptor();
			mesh->setGeometryDescriptors(NS::Array::array(geometry));
			auto scene = MTL::InstanceAccelerationStructureDescriptor::descriptor();
			scene->setInstanceCount(1);
			using Instance = MTL::AccelerationStructureInstanceDescriptor;
			if (!Built)
			{
				auto kernel = Function(RaySource, "shadow");
				NS::Error* error = nullptr;
				Trace = NS::TransferPtr(Gpu->newComputePipelineState(kernel.get(), &error));
				Check(Trace.get() != nullptr, "Create shadow ray pipeline", error);
				auto sizes = Gpu->accelerationStructureSizes(mesh);
				Bottom = NS::TransferPtr(Gpu->newAccelerationStructure(sizes.accelerationStructureSize));
				Instances = NS::TransferPtr(Gpu->newBuffer(sizeof(Instance), MTL::ResourceStorageModeShared));
				Check(Bottom && Instances, "Allocate triangle acceleration structure");
			}
			scene->setInstanceDescriptorBuffer(Instances.get());
			scene->setInstancedAccelerationStructures(NS::Array::array(Bottom.get()));
			if (!Built)
			{
				auto sizes = Gpu->accelerationStructureSizes(scene);
				Top = NS::TransferPtr(Gpu->newAccelerationStructure(sizes.accelerationStructureSize));
				auto bytes = std::max(sizes.buildScratchBufferSize, Gpu->accelerationStructureSizes(mesh).buildScratchBufferSize);
				Scratch = NS::TransferPtr(Gpu->newBuffer(bytes, MTL::ResourceStorageModePrivate));
				Check(Top && Scratch, "Allocate scene acceleration structure");
			}
			Instance instance{};
			instance.transformationMatrix = MTL::PackedFloat4x3({.45f, 0, 0}, {0, .8f, 0}, {0, 0, 1}, {x, 0, 0});
			instance.mask = 255;
			std::memcpy(Instances->contents(), &instance, sizeof(instance));
			// Separate encoders allow Metal to order scratch reuse and the BLAS dependency.
			auto build = [&](MTL::AccelerationStructure* target, MTL::AccelerationStructureDescriptor* desc)
			{
				auto encoder = command->accelerationStructureCommandEncoder();
				Check(encoder != nullptr, "Create acceleration encoder");
				encoder->buildAccelerationStructure(target, desc, Scratch.get(), 0);
				encoder->endEncoding();
			};
			if (!Built)
				build(Bottom.get(), mesh);
			build(Top.get(), scene);
			auto encoder = command->computeCommandEncoder();
			Check(encoder != nullptr, "Create shadow compute encoder");
			encoder->setComputePipelineState(Trace.get());
			encoder->setAccelerationStructure(Top.get(), 0);
			encoder->useResource(Bottom.get(), MTL::ResourceUsageRead);
			encoder->setTexture(Target.get(), 0);
			encoder->dispatchThreads(MTL::Size(Target->width(), Target->height(), 1), MTL::Size(8, 8, 1));
			encoder->endEncoding();
		}
	};

	ShadowMask::ShadowMask(Device& device, const MeshAsset& mesh, uint32_t width, uint32_t height) : m_State(std::make_unique<State>())
	{
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto& s = *m_State;
		s.Gpu = device.GetHandle();
		s.Queue = device.GetCommandQueue();
		auto indices = mesh.IndexData();
		auto vertices = mesh.VertexData();
		if (!width || !height || width > 8192 || height > 8192 || indices.empty() || indices.size() % 3 ||
			std::ranges::any_of(indices, [&](auto i)
								{ return i >= vertices.size(); }))
			throw std::invalid_argument("Invalid shadow mesh or extent");
		std::vector<std::array<float, 3>> positions;
		positions.reserve(vertices.size());
		for (auto& v : vertices)
			positions.push_back(v.Position);
		s.Count = indices.size();
		s.Positions = NS::TransferPtr(s.Gpu->newBuffer(positions.data(), positions.size() * sizeof(positions.front()), MTL::ResourceStorageModeShared));
		s.Indices = NS::TransferPtr(s.Gpu->newBuffer(indices.data(), indices.size_bytes(), MTL::ResourceStorageModeShared));
		auto texture = MTL::TextureDescriptor::texture2DDescriptor(MTL::PixelFormatR8Unorm, width, height, false);
		texture->setStorageMode(MTL::StorageModeShared);
		texture->setUsage(MTL::TextureUsageRenderTarget | MTL::TextureUsageShaderWrite);
		s.Target = NS::TransferPtr(s.Gpu->newTexture(texture));
		Check(s.Positions && s.Indices && s.Target, "Allocate shadow resources");
		auto vs = s.Function(RasterSource, "project"), fs = s.Function(RasterSource, "occlusion");
		auto pipeline = NS::TransferPtr(MTL::RenderPipelineDescriptor::alloc()->init());
		pipeline->setVertexFunction(vs.get());
		pipeline->setFragmentFunction(fs.get());
		pipeline->colorAttachments()->object(0)->setPixelFormat(MTL::PixelFormatR8Unorm);
		NS::Error* error = nullptr;
		s.Raster = NS::TransferPtr(s.Gpu->newRenderPipelineState(pipeline.get(), &error));
		Check(s.Raster.get() != nullptr, "Create raster shadow pipeline", error);
	}

	ShadowMask::~ShadowMask() = default;

	ShadowFrame ShadowMask::Render(float translationX, bool requestRays)
	{
		if (!std::isfinite(translationX))
			throw std::invalid_argument("Invalid shadow translation");
		auto pool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
		auto& s = *m_State;
		auto command = s.Queue->commandBuffer();
		Check(command != nullptr, "Create shadow command buffer");
		ShadowFrame result;
		result.Traced = requestRays && s.Gpu->supportsRaytracing();
		if (result.Traced)
			s.Cast(command, translationX);
		else
			s.Draw(command, translationX);
		command->commit();
		command->waitUntilCompleted();
		Check(command->status() == MTL::CommandBufferStatusCompleted, "Shadow pass failed", command->error());
		result.GpuMs = (command->GPUEndTime() - command->GPUStartTime()) * 1000;
		result.Bytes = s.Positions->allocatedSize() + s.Indices->allocatedSize() + s.Target->allocatedSize();
		if (result.Traced)
		{
			s.Built = true;
			result.Bytes += s.Bottom->allocatedSize() + s.Top->allocatedSize() + s.Instances->allocatedSize() + s.Scratch->allocatedSize();
		}
		const auto w = s.Target->width(), h = s.Target->height();
		result.Pixels.resize(w * h);
		s.Target->getBytes(result.Pixels.data(), w, MTL::Region(0, 0, w, h), 0);
		return result;
	}
} // namespace Mixture::Metal
