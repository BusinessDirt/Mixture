#pragma once

#include "Mixture/Core/Base.hpp"

namespace Mixture::RHI
{
    enum class MaterialMode : uint8_t { None, Conventional, Indexed };
    inline constexpr uint32_t MaterialPageSize = 4;

    /** Logical set 3 contains separate images and samplers. Metal reflects
     * a single argument buffer for an indexed page. */
    struct MaterialLayout
    {
        MaterialMode Mode = MaterialMode::None;
        uint32_t NativeSlot = 0;
        uint32_t SamplerSlot = 0;

        /** Generic setters cannot overwrite a material page or its sampler. */
        bool ReservesSet(uint32_t set) const { return Mode != MaterialMode::None && set == 3; }
    };

	/**
	 * @brief Defines the programmable stage of the rendering pipeline that a shader belongs to.
	 */
	enum class ShaderStage
	{
		/**
		 * @brief The vertex shader stage, processing individual vertices.
		 */
		Vertex = 0x00000001,

		/**
		 * @brief The fragment shader stage, processing fragments (pixels).
		 */
		Fragment = 0x00000010,

		/**
		 * @brief The compute shader stage, for general-purpose computing.
		 */
		Compute = 0x00000020
	};

	/**
	 * @brief Stable identity used to cache objects derived from shader code.
	 *
	 * StableID identifies the logical shader asset, while Version changes each
	 * time that asset is reloaded. Stage distinguishes entry points within it.
	 */
	struct ShaderIdentity
	{
		uint64_t StableID = 0;
		uint64_t Version = 0;
		ShaderStage Stage = ShaderStage::Vertex;
        MaterialMode Material = MaterialMode::None;

		bool operator==(const ShaderIdentity&) const = default;

		explicit operator bool() const
		{
			return StableID != 0 && Version != 0;
		}
	};

	inline std::string ToString(ShaderStage stage)
	{
		uint32_t value = static_cast<uint32_t>(stage);

		if (value == 0)
			return "None";

		std::string result;

		if (value & static_cast<uint32_t>(ShaderStage::Vertex))
		{
			result += "Vertex";
		}

		if (value & static_cast<uint32_t>(ShaderStage::Fragment))
		{
			if (!result.empty())
				result += " | ";
			result += "Fragment";
		}

		if (value & static_cast<uint32_t>(ShaderStage::Compute))
		{
			if (!result.empty())
				result += " | ";
			result += "Compute";
		}

		return result.empty() ? "Unknown" : result;
	}
} // namespace Mixture::RHI
