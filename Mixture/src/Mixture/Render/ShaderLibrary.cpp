#include "mxpch.hpp"
#include "Mixture/Render/ShaderLibrary.hpp"
#include "Mixture/Assets/Shaders/ShaderAsset.hpp"
#include "Mixture/Render/PipelineCache.hpp"

#include "Mixture/Render/Material.hpp"
#include <algorithm>
#include <mutex>

namespace Mixture
{
	RHI::IGraphicsDevice* ShaderLibrary::s_Device = nullptr;
	std::unordered_map<ShaderCacheKey, Ref<RHI::IShader>, ShaderCacheKeyHash> ShaderLibrary::s_Cache;
	std::unordered_map<UUID, uint64_t> ShaderLibrary::s_Versions;
	std::mutex ShaderLibrary::s_Mutex;

	bool ShaderLibrary::SupportsSurface(const ShaderAsset& asset)
    {
        for (auto mode : {RHI::MaterialMode::None, RHI::MaterialMode::Conventional, RHI::MaterialMode::Indexed})
        {
            const auto* variant = asset.Variant(mode);
            if (!variant)
                continue;
            const auto& reflection = variant->GetReflectionData();
            if (!variant->IsValid() || !reflection.EntryPoints.contains(RHI::ShaderStage::Fragment) ||
                reflection.Material.Mode != mode || !reflection.ValidMaterialLayout() ||
                reflection.RoughnessFloatOffset != offsetof(MaterialData, Roughness))
                return false;
            if (!std::ranges::any_of(reflection.UniformBuffers, [](const auto& buffer)
            {
                return buffer.Name == "u_Material" && buffer.Set == 1 && buffer.Binding == 0 &&
                       buffer.Count == 1 && buffer.Size <= sizeof(MaterialData) &&
                       buffer.Size >= offsetof(MaterialData, Roughness) + sizeof(float);
            }))
                return false;
        }
        return true;
    }

    void ShaderLibrary::Init(RHI::IGraphicsDevice& device)
	{
		std::scoped_lock lock(s_Mutex);
		if (s_Device == &device)
			return;

		s_Cache.clear();
		s_Device = &device;

		AssetManager::Get().SetUploader(AssetType::Shader, Prepare);
	}

	auto ShaderLibrary::Prepare(const Ref<IAsset>& candidate) -> AssetManager::CommitUpload
	{
		auto asset = std::dynamic_pointer_cast<ShaderAsset>(candidate);
		if (!asset || !asset->IsValid())
			return {};
		const auto id = asset->GetID();
		std::scoped_lock lock(s_Mutex);
		if (!s_Device)
			return {};
		const uint64_t version = s_Versions[id] + 1;
		decltype(s_Cache) stages;
		for (const auto& [key, shader] : s_Cache)
		{
			if (key.AssetID != id)
				continue;
			RHI::ShaderIdentity identity{.StableID = static_cast<uint64_t>(id), .Version = version, .Stage = key.Stage, .Material = key.Material};
            const auto* variant = asset->Variant(key.Material);
            if (!variant)
                return {};
			auto next = s_Device->CreateShader(variant->GetBufferPointer(), variant->GetBufferSize(),
											   key.Stage, identity, variant->GetReflectionData());
			if (!next)
				return {};
			stages.emplace(key, std::move(next));
		}

		auto pipelines = PipelineCache::PrepareReplacement(static_cast<uint64_t>(id),
														   [&](RHI::ShaderIdentity identity) -> RHI::IShader*
														   {
															   ShaderCacheKey key{.AssetID = UUID(identity.StableID), .Stage = identity.Stage, .Material = identity.Material};
															   auto& source = key.AssetID == id ? stages : s_Cache;
															   auto it = source.find(key);
															   return it == source.end() ? nullptr : it->second.get();
														   });
		if (!pipelines)
			return {};

		return [id, version, stages = std::move(stages), pipelines = std::move(pipelines)]() -> void
		{
			std::scoped_lock lock(s_Mutex);
			pipelines();
			for (const auto& [key, shader] : stages)
				s_Cache.at(key) = shader;
			s_Versions[id] = version;
			OPAL_INFO("AssetManager", "Reloaded Shader Asset: {} generation {}", (uint64_t)id, version);
		};
	}

	void ShaderLibrary::Shutdown()
	{
		AssetManager::Get().SetUploader(AssetType::Shader, {});
		{
			std::scoped_lock lock(s_Mutex);
			s_Cache.clear();
			s_Versions.clear();
			s_Device = nullptr;
		}

		PipelineCache::Clear();
	}

	auto ShaderLibrary::IsInitialized() -> bool
	{
		std::scoped_lock lock(s_Mutex);
		return s_Device != nullptr;
	}

	auto ShaderLibrary::GetShader(AssetHandle handle, RHI::ShaderStage stage) -> RHI::IShader*
	{
		return AcquireShader(handle, stage).get();
	}

	auto ShaderLibrary::AcquireShader(AssetHandle handle, RHI::ShaderStage stage, RHI::MaterialMode mode) -> Ref<RHI::IShader>
	{
		if (!handle)
			return nullptr;

		ShaderCacheKey key = {.AssetID = handle.ID, .Stage = stage, .Material = mode};
		uint64_t version = 0;
		RHI::IGraphicsDevice* device = nullptr;

		{
			std::scoped_lock lock(s_Mutex);
			version = s_Versions.try_emplace(handle.ID, 1).first->second;
			auto it = s_Cache.find(key);
			if (it != s_Cache.end())
				return it->second;

			device = s_Device;
			if (!device)
				return nullptr;
		}

		// Load and Create
		auto shaderAsset = AssetManager::Get().GetResource<ShaderAsset>(handle);
		if (const auto* variant = shaderAsset ? shaderAsset->Variant(mode) : nullptr; variant && variant->IsValid())
		{
			const RHI::ShaderIdentity identity{.StableID = static_cast<uint64_t>(handle.ID), .Version = version, .Stage = stage, .Material = mode};
			auto shader = device->CreateShader(
				variant->GetBufferPointer(), variant->GetBufferSize(), stage, identity,
				variant->GetReflectionData());
			if (!shader)
				return nullptr;

			Ref<RHI::IShader> result;
			bool versionChanged = false;
			{
				std::scoped_lock lock(s_Mutex);
				versionChanged = s_Versions[handle.ID] != version;
				if (!versionChanged)
				{
					auto it = s_Cache.try_emplace(key, shader).first;
					result = it->second;
				}
			}

			// A reload raced this creation. Discard the stale object and resolve
			// the current version instead of reintroducing old code into the cache.
			if (versionChanged)
				return AcquireShader(handle, stage, mode);
			return result;
		}

		OPAL_ERROR("AssetManager", "Failed to resolve ShaderAsset for UUID: {}", (uint64_t)handle.ID);
		return nullptr;
	}

	void ShaderLibrary::Reload(AssetHandle handle)
	{
		if (!handle.ID.IsValid())
			return;

		{
			std::scoped_lock lock(s_Mutex);
			uint64_t& version = s_Versions[handle.ID];
			if (version == 0)
				version = 1;
			++version;

			// Remove all stage variants for the reloaded asset.
			for (auto it = s_Cache.begin(); it != s_Cache.end();)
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
			std::scoped_lock lock(s_Mutex);
			s_Cache.clear();
			s_Versions.clear();
		}

		PipelineCache::Clear();
	}
} // namespace Mixture
