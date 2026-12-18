#include "mxpch.hpp"
#include "Mixture/Render/PipelineCache.hpp"

namespace Mixture {

    RHI::IGraphicsDevice* PipelineCache::s_Device = nullptr;
    std::mutex PipelineCache::s_Mutex;
    std::unordered_map<PipelineCache::PipelineKey, Ref<RHI::IPipeline>, PipelineCache::PipelineKeyHash> PipelineCache::s_Cache;

    PipelineCache::PipelineKey PipelineCache::MakeKey(const RHI::PipelineDesc& desc)
    {
        PipelineKey key;
        if (desc.VertexShader) key.VertexShader = desc.VertexShader->GetIdentity();
        if (desc.FragmentShader) key.FragmentShader = desc.FragmentShader->GetIdentity();
        key.Rasterizer = desc.Rasterizer;
        key.DepthStencil = desc.DepthStencil;
        key.Blend = desc.Blend;
        key.Samples = desc.Samples;
        key.VertexBindings = desc.VertexBindings;
        key.Topology = desc.Topology;
        key.ColorAttachmentFormats = desc.ColorAttachmentFormats;
        key.DepthAttachmentFormat = desc.DepthAttachmentFormat;
        return key;
    }

    void PipelineCache::Init(RHI::IGraphicsDevice& device)
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        if (s_Device == &device) return;

        s_Cache.clear();
        s_Device = &device;
    }

    void PipelineCache::Shutdown()
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        s_Cache.clear();
        s_Device = nullptr;
    }

    bool PipelineCache::IsInitialized()
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        return s_Device != nullptr;
    }

    Ref<RHI::IPipeline> PipelineCache::AcquirePipeline(const RHI::PipelineDesc& desc)
    {
        const PipelineKey key = MakeKey(desc);
        if (!key.VertexShader || (desc.FragmentShader && !key.FragmentShader))
        {
            OPAL_ERROR("Core/Render", "Pipeline shaders require stable identities before caching!");
            return nullptr;
        }

        std::lock_guard<std::mutex> lock(s_Mutex);
        auto it = s_Cache.find(key);
        if (it != s_Cache.end())
            return it->second;

        if (!s_Device)
        {
            OPAL_ERROR("Core/Render", "PipelineCache not initialized!");
            return nullptr;
        }

        Ref<RHI::IPipeline> pipeline = s_Device->CreatePipeline(desc);
        if (!pipeline || !pipeline->IsValid()) return nullptr;

        s_Cache[key] = pipeline;
        return pipeline;
    }

    std::function<void()> PipelineCache::PrepareReplacement(uint64_t id,
        const std::function<RHI::IShader*(RHI::ShaderIdentity)>& resolve)
    {
        std::lock_guard lock(s_Mutex);
        decltype(s_Cache) replacements;
        for (const auto& [key, pipeline] : s_Cache)
        {
            if (key.VertexShader.StableID != id && key.FragmentShader.StableID != id) continue;
            RHI::PipelineDesc desc;
            desc.VertexShader = resolve(key.VertexShader);
            if (key.FragmentShader) desc.FragmentShader = resolve(key.FragmentShader);
            if (!desc.VertexShader || (key.FragmentShader && !desc.FragmentShader)) return {};
            desc.Rasterizer = key.Rasterizer;
            desc.DepthStencil = key.DepthStencil;
            desc.Blend = key.Blend;
            desc.Samples = key.Samples;
            desc.VertexBindings = key.VertexBindings;
            desc.Topology = key.Topology;
            desc.ColorAttachmentFormats = key.ColorAttachmentFormats;
            desc.DepthAttachmentFormat = key.DepthAttachmentFormat;
            auto next = s_Device->CreatePipeline(desc);
            if (!next || !next->IsValid()) return {};
            replacements.emplace(MakeKey(desc), std::move(next));
        }

        return [id, replacements = std::move(replacements)]() mutable {
            std::lock_guard lock(s_Mutex);
            std::erase_if(s_Cache, [id](const auto& entry) {
                return entry.first.VertexShader.StableID == id || entry.first.FragmentShader.StableID == id;
            });
            s_Cache.merge(replacements);
        };
    }

    void PipelineCache::InvalidateShader(uint64_t stableShaderID)
    {
        if (stableShaderID == 0) return;

        std::lock_guard<std::mutex> lock(s_Mutex);
        for (auto it = s_Cache.begin(); it != s_Cache.end(); )
        {
            if (it->first.VertexShader.StableID == stableShaderID
                || it->first.FragmentShader.StableID == stableShaderID)
            {
                it = s_Cache.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    void PipelineCache::Clear()
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        s_Cache.clear();
    }
}
