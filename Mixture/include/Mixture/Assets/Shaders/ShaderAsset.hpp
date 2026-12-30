#pragma once

/**
 * @file ShaderAsset.hpp
 * @brief Asset representation of a compiled shader.
 */

#include "Mixture/Core/Base.hpp"

#include "Mixture/Assets/IAsset.hpp"
#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"

namespace Mixture
{
	/**
	 * @brief Represents a shader asset containing compiled bytecode.
	 */
	class ShaderAsset : public IAsset
	{
	public:
		/**
		 * @brief Constructs a ShaderAsset.
		 *
		 * @param id The asset ID.
		 * @param name The asset name.
		 * @param byteCode The compiled shader bytecode (SPIR-V, DXIL, etc.).
		 */
		ShaderAsset(UUID id, const std::string& name, std::vector<uint8_t> byteCode,
					ShaderReflectionData reflection, Ref<ShaderAsset> conventional = {}, Ref<ShaderAsset> indexed = {})
			: m_ID(id), m_Name(name), m_ByteCode(std::move(byteCode)), m_Reflection(std::move(reflection)),
              m_Conventional(std::move(conventional)), m_Indexed(std::move(indexed))
		{
		}

		virtual ~ShaderAsset() = default;

		// --- IAsset Interface ---
		UUID GetID() const override
		{
			return m_ID;
		}

		AssetType GetType() const override
		{
			return AssetType::Shader;
		}

		const std::string& GetName() const override
		{
			return m_Name;
		}

		size_t GetMemoryUsage() const override
		{
			return sizeof(*this) + m_ByteCode.size() + m_Name.capacity() +
                   (m_Conventional ? m_Conventional->GetMemoryUsage() : 0) +
                   (m_Indexed ? m_Indexed->GetMemoryUsage() : 0);
		}

		// --- Shader Specific API ---

		/**
		 * @brief Gets a pointer to the start of the bytecode blob.
		 *
		 * @return const void* Pointer to the data.
		 */
		const void* GetBufferPointer() const
		{
			return m_ByteCode.data();
		}

		/**
		 * @brief Gets the size of the bytecode blob in bytes.
		 *
		 * @return size_t Size in bytes.
		 */
		size_t GetBufferSize() const
		{
			return m_ByteCode.size();
		}

		/**
		 * @brief Checks if the shader asset is valid (has bytecode).
		 *
		 * @return true If valid.
		 */
		bool IsValid() const
		{
			return !m_ByteCode.empty();
		}

		const ShaderReflectionData& GetReflectionData() const
		{
			return m_Reflection;
		}

        /** Borrow a variant from the same immutable hot-reload generation. */
        const ShaderAsset* Variant(RHI::MaterialMode mode) const
        {
            switch (mode)
            {
            case RHI::MaterialMode::None: return this;
            case RHI::MaterialMode::Conventional: return m_Conventional.get();
            case RHI::MaterialMode::Indexed: return m_Indexed.get();
            }
            return nullptr;
        }

    private:
		UUID m_ID;
		std::string m_Name;
		std::vector<uint8_t> m_ByteCode;
		ShaderReflectionData m_Reflection;
        Ref<ShaderAsset> m_Conventional;
        Ref<ShaderAsset> m_Indexed;
	};
} // namespace Mixture
