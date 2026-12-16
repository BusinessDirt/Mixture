#include "mxpch.hpp"
#include "Mixture/Render/ShaderLibrary.hpp"
#include "Mixture/Assets/Shaders/ShaderAsset.hpp"
#include "Mixture/Render/PipelineCache.hpp"

namespace Mixture
{
    RHI::IGraphicsDevice* ShaderLibrary::s_Device = nullptr;
    std::unordered_map<ShaderCacheKey, Ref<RHI::IShader>, ShaderCacheKeyHash> ShaderLibrary::s_Cache;
    std::unordered_map<UUID, uint64_t> ShaderLibrary::s_Versions;
    std::mutex ShaderLibrary::s_Mutex;

    void ShaderLibrary::Init(RHI::IGraphicsDevice& device)
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        if (s_Device == &device) return;

        s_Cache.clear();
        s_Device = &device;

        AssetManager::Get().SetUploader(AssetType::Shader, Prepare);
    }

    AssetManager::CommitUpload ShaderLibrary::Prepare(const Ref<IAsset>& candidate)
    {
        auto asset = std::dynamic_pointer_cast<ShaderAsset>(candidate);
        if (!asset || !asset->IsValid()) return {};
        const auto id = asset->GetID();
        std::lock_guard lock(s_Mutex);
        if (!s_Device) return {};
        const uint64_t version = s_Versions[id] + 1;
        decltype(s_Cache) stages;
        for (const auto& [key, shader] : s_Cache)
        {
            if (key.AssetID != id) continue;
            RHI::ShaderIdentity identity{ static_cast<uint64_t>(id), version, key.Stage };
            auto next = s_Device->CreateShader(asset->GetBufferPointer(), asset->GetBufferSize(),
                key.Stage, identity, asset->GetReflectionData());
            if (!next) return {};
            stages.emplace(key, std::move(next));
        }

        auto pipelines = PipelineCache::PrepareReplacement(static_cast<uint64_t>(id),
            [&](RHI::ShaderIdentity identity) -> RHI::IShader* {
                ShaderCacheKey key{ UUID(identity.StableID), identity.Stage };
                auto& source = key.AssetID == id ? stages : s_Cache;
                auto it = source.find(key);
                return it == source.end() ? nullptr : it->second.get();
            });
        if (!pipelines) return {};

        return [id, version, stages = std::move(stages), pipelines = std::move(pipelines)] {
            std::lock_guard lock(s_Mutex);
            pipelines();
            for (const auto& [key, shader] : stages) s_Cache.at(key) = shader;
            s_Versions[id] = version;
            OPAL_INFO("AssetManager", "Reloaded Shader Asset: {} generation {}", (uint64_t)id, version);
        };
    }

    void ShaderLibrary::Shutdown()
    {
        AssetManager::Get().SetUploader(AssetType::Shader, {});
        {
            std::lock_guard lock(s_Mutex);
            s_Cache.clear();
            s_Versions.clear();
            s_Device = nullptr;
        }

        PipelineCache::Clear();
    }

    bool ShaderLibrary::IsInitialized()
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        return s_Device != nullptr;
    }

    RHI::IShader* ShaderLibrary::GetShader(AssetHandle handle, RHI::ShaderStage stage)
    {
        return AcquireShader(handle, stage).get();
    }

    Ref<RHI::IShader> ShaderLibrary::AcquireShader(AssetHandle handle, RHI::ShaderStage stage)
    {
        if (!handle) return nullptr;

        ShaderCacheKey key = { handle.ID, stage };
        uint64_t version = 0;
        RHI::IGraphicsDevice* device = nullptr;

        {
            std::lock_guard<std::mutex> lock(s_Mutex);
            version = s_Versions.try_emplace(handle.ID, 1).first->second;
            auto it = s_Cache.find(key);
            if (it != s_Cache.end())
                return it->second;

            device = s_Device;
            if (!device) return nullptr;
        }

        // Load and Create
        auto shaderAsset = AssetManager::Get().GetResource<ShaderAsset>(handle);
        if (shaderAsset && shaderAsset->IsValid())
        {
            const RHI::ShaderIdentity identity{ static_cast<uint64_t>(handle.ID), version, stage };
            auto shader = device->CreateShader(
                shaderAsset->GetBufferPointer(), shaderAsset->GetBufferSize(), stage, identity,
                shaderAsset->GetReflectionData());
            if (!shader) return nullptr;

            Ref<RHI::IShader> result;
            bool versionChanged = false;
            {
                std::lock_guard<std::mutex> lock(s_Mutex);
                versionChanged = s_Versions[handle.ID] != version;
                if (!versionChanged)
                {
                    auto it = s_Cache.try_emplace(key, shader).first;
                    result = it->second;
                }
            }

            // A reload raced this creation. Discard the stale object and resolve
            // the current version instead of reintroducing old code into the cache.
            if (versionChanged) return AcquireShader(handle, stage);
            return result;
        }

        OPAL_ERROR("AssetManager", "Failed to resolve ShaderAsset for UUID: {}", (uint64_t)handle.ID);
        return nullptr;
    }

    void ShaderLibrary::Reload(AssetHandle handle)
    {
        if (!handle.ID.IsValid()) return;

        {
            std::lock_guard<std::mutex> lock(s_Mutex);
            uint64_t& version = s_Versions[handle.ID];
            if (version == 0) version = 1;
            ++version;

            // Remove all stage variants for the reloaded asset.
            for (auto it = s_Cache.begin(); it != s_Cache.end(); )
            {
                if (it->first.AssetID == handle.ID)
                    it = s_Cache.erase(it);
                else
                    ++it;
            }
        }

        PipelineCache::InvalidateShader(static_cast<uint64_t>(handle.ID));

        OPAL_INFO("AssetManager", "Reloaded Shader Asset: {}", (uint64_t)handle.ID);
    }

    void ShaderLibrary::Clear()
    {
        {
            std::lock_guard<std::mutex> lock(s_Mutex);
            s_Cache.clear();
            s_Versions.clear();
        }

        PipelineCache::Clear();
    }
}
