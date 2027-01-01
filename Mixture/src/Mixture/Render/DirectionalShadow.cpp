#include "mxpch.hpp"
#include "Mixture/Render/DirectionalShadow.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"
#include "Mixture/Assets/Shaders/ShaderCompiler.hpp"
#include "Mixture/Render/Graph/RenderGraph.hpp"
#include <bit>
#include <cmath>
#include <stdexcept>

namespace Mixture
{
	namespace
	{
		// One tightly packed storage buffer avoids optional descriptor indexing.
		// Header: width, height, triangle count. Each triangle occupies nine floats.
		constexpr auto Source = R"slang(
[[vk::binding(0,0)]] RWStructuredBuffer<uint> words;
float3 pointAt(uint n) {
    return float3(asfloat(words[n]),asfloat(words[n+1]),asfloat(words[n+2]));
}
[shader("compute")]
[numthreads(1,1,1)]
void main(uint3 id:SV_DispatchThreadID) {
    float2 uv=(float2(id.xy)+0.5)/float2(words[0],words[1]);
    float3 origin=float3(2*uv.x-1,1-2*uv.y,1);
    float3 direction=float3(0,0,-1);
    uint result=0;
    for(uint i=0;i<words[2];++i){
        uint n=3+i*9;
        float3 a=pointAt(n),e1=pointAt(n+3)-a,e2=pointAt(n+6)-a;
        float3 p=cross(direction,e2);
        float det=dot(e1,p);
        if(abs(det)<1e-8) continue;
        float3 d=origin-a,q=cross(d,e1);
        float u=dot(d,p)/det,v=dot(direction,q)/det,t=dot(e2,q)/det;
        if(u>=0 && v>=0 && u+v<=1 && t>=.001 && t<=2) {result=255;break;}
    }
    words[3+9*words[2]+id.y*words[0]+id.x]=result;
}
)slang";
	} // namespace

	DirectionalShadow::DirectionalShadow(RHI::IGraphicsContext& context) : m_Context(context)
	{
		if (context.GetAPI() != RHI::GraphicsAPI::Vulkan || !context.SupportsCompute(context.Queues().Compute))
			throw std::invalid_argument("Directional compute shadow requires a Vulkan compute queue");
		auto program = ShaderCompiler::CompileDetailed(Source, RHI::GraphicsAPI::Vulkan);
		if (!program.Succeeded())
			throw std::runtime_error(program.Diagnostics);
		auto& device = context.GetDevice();
		constexpr auto stage = RHI::ShaderStage::Compute;
		auto shader = device.CreateShader(program.Bytecode.data(), program.Bytecode.size(), stage, {1041, 1, stage}, program.Reflection);
		if (!shader)
			throw std::runtime_error("Shadow shader creation failed");
		m_Pipeline = device.CreateComputePipeline(*shader);
		if (!m_Pipeline || !m_Pipeline->IsValid())
			throw std::runtime_error("Shadow pipeline creation failed");
	}

	auto DirectionalShadow::Render(const MeshAsset& mesh, uint32_t width, uint32_t height, float translationX) -> std::vector<uint8_t>
	{
		auto vertices = mesh.VertexData();
		auto indices = mesh.IndexData();
		if (!width || !height || width > 4096 || height > 4096 || indices.empty() || indices.size() % 3 || indices.size() > 3 * 64 || !std::isfinite(translationX))
			throw std::invalid_argument("Expected a bounded receiver and 1 to 64 indexed triangles");
		std::vector<uint32_t> words = {width, height, static_cast<uint32_t>(indices.size() / 3)};
		for (auto i : indices)
		{
			if (i >= vertices.size())
				throw std::invalid_argument("Invalid shadow vertex index");
			const auto& p = vertices[i].Position;
			words.push_back(std::bit_cast<uint32_t>(p[0] * .45f + translationX));
			words.push_back(std::bit_cast<uint32_t>(p[1] * .8f));
			words.push_back(std::bit_cast<uint32_t>(p[2]));
		}
		const auto offset = words.size();
		words.resize(offset + width * height);
		auto bytes = std::as_writable_bytes(std::span(words));
		auto& device = m_Context.GetDevice();
		auto source = device.CreateBuffer({bytes.size(), RHI::BufferUsage::TransferSrc}, bytes);
		auto destination = device.CreateBuffer({bytes.size(), RHI::BufferUsage::TransferDst});
		if (!source || !destination)
			throw std::runtime_error("Shadow staging allocation failed");
		RenderGraph graph(device);
		graph.Retain(source);
		graph.Retain(destination);
		graph.Retain(m_Pipeline);
		auto input = graph.ImportResource("Shadow vertices", source, RHI::ExternalState::HostReady());
		auto storage = graph.CreateResource("Shadow visibility", RHI::BufferDesc{bytes.size(), RHI::BufferUsage::Storage});
		auto output = graph.ImportResource("Shadow mask", destination, RHI::ExternalState::HostReady());
		auto copy = [&](const char* name, QueueKind queue, RGResourceHandle from, RGResourceHandle to)
		{
			graph.AddPass<int>(name, [&](RenderGraphBuilder& builder, int&)
							   {
builder.SetQueue(queue);
builder.Use(from,RGStage::Transfer,RGAccess::Read,RHI::ResourceState::CopySource);
builder.Use(to,RGStage::Transfer,RGAccess::Write,RHI::ResourceState::CopyDest);
builder.SetSideEffect(); }, [from, to, size = bytes.size()](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
							   { list->CopyBuffer(*registry.GetBuffer(from), *registry.GetBuffer(to), size); });
		};
		copy("Shadow upload", QueueKind::Transfer, input, storage);
		graph.AddPass<int>("Shadow rays", [&](RenderGraphBuilder& builder, int&)
						   {
builder.SetQueue(QueueKind::Compute);
builder.Use(storage,RGStage::Compute,RGAccess::ReadWrite,RHI::ResourceState::UnorderedAccess); }, [this, storage, width, height](const RenderGraphRegistry& registry, const int&, RHI::ICommandList* list)
						   {
list->BindComputePipeline(*m_Pipeline);
list->SetStorageBuffer(0,*registry.GetBuffer(storage));
list->Dispatch(width,height,1); });
		copy("Shadow readback", QueueKind::Graphics, storage, output);
		graph.Compile(m_Context.Queues());
		graph.ExecuteBatches(m_Context);
		device.WaitForIdle();
		destination->Readback(bytes);
		return {words.begin() + static_cast<std::ptrdiff_t>(offset), words.end()};
	}
} // namespace Mixture
