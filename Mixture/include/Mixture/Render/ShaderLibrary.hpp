#pragma once

/**
 * @file ShaderLibrary.hpp
 * @brief Library for managing loaded shader instances.
 */

#include "Mixture/Render/RHI/IPipeline.hpp"
#include "Mixture/Render/RHI/IGraphicsDevice.hpp"
#include "Mixture/Assets/AssetManager.hpp"
#include "Mixture/Util/Util.hpp"

#include <functional>
#include <unordered_map>

namespace Mixture
{
	class ShaderAsset;

    // The Key
	struct ShaderCacheKey
	{
		UUID AssetID;
		RHI::ShaderStage Stage;
        RHI::MaterialMode Material = RHI::MaterialMode::None;

		bool operator==(const ShaderCacheKey& other) const
		{
			return AssetID == other.AssetID && Stage == other.Stage && Material == other.Material;
		}
	};

	// The Hash Function
	struct ShaderCacheKeyHash
	{
		std::size_t operator()(const ShaderCacheKey& key) const
		{
			std::size_t seed = 0;
			Util::HashCombine(seed, key.AssetID, key.Stage, key.Material);
			return seed;
		}
	};

	/**
	 * @brief Manages the lifecycle of RHI shader objects and maps them to AssetHandles.
	 */
	class ShaderLibrary
	{
	public:
		/** CPU-only check for the v1 surface ABI across compiled variants. */
        static bool SupportsSurface(const ShaderAsset& asset);

        static void Init(RHI::IGraphicsDevice& device);
		static void Shutdown();

		/** @brief Returns whether the library is bound to a graphics device. */
		static bool IsInitialized();

		/**
		 * @brief Retrieves an RHI shader for the given asset handle.
		 * Creates the shader if it doesn't exist in the library.
		 */
		static RHI::IShader* GetShader(AssetHandle handle, RHI::ShaderStage stage);

		/** Returns shared ownership for frame retention and lifetime-safe consumers. */
		static Ref<RHI::IShader> AcquireShader(AssetHandle handle, RHI::ShaderStage stage,
                                              RHI::MaterialMode mode = RHI::MaterialMode::None);

		/**
		 * @brief Forces a reload of a shader from its asset.
		 */
		static void Reload(AssetHandle handle);

		/**
		 * @brief Clears all cached shaders.
		 */
		static void Clear();

    private:
        friend class AssetManager;
        // Prepared and applied in one publication boundary. No intervening pipeline creation.
		static RHI::IGraphicsDevice* s_Device;
		static std::function<uint64_t()> Prepare(const Ref<IAsset>& candidate);
		static std::unordered_map<ShaderCacheKey, Ref<RHI::IShader>, ShaderCacheKeyHash> s_Cache;
		static std::unordered_map<UUID, uint64_t> s_Versions;
		static std::mutex s_Mutex;
	};
} // namespace Mixture
