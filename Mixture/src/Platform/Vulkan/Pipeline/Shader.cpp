#include "mxpch.hpp"
#include "Platform/Vulkan/Pipeline/Shader.hpp"

#include "Platform/Vulkan/Device.hpp"

#include <spirv_reflect.h>
#include <span>
#include <unordered_set>
#include <stdexcept>
#include <cstring>
#include <utility>

namespace Mixture::Vulkan
{
    namespace
    {
        bool FixedUnitWorkgroup(std::span<const uint32_t> words, const char* entryName)
        {
            spv_reflect::ShaderModule module(words.size_bytes(), words.data());
            if (module.GetResult() != SPV_REFLECT_RESULT_SUCCESS)
                return false;
            const auto* entry = spvReflectGetEntryPoint(&module.GetShaderModule(), entryName);
            if (!entry || entry->shader_stage != SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT ||
                entry->local_size.x != 1 || entry->local_size.y != 1 || entry->local_size.z != 1)
                return false;

            // A WorkgroupSize builtin overrides LocalSize. In particular glslc
            // may emit LocalSize 1 1 1 beside a specialization-dependent vector.
            // Accept only a literal composite of three fixed unit constants.
            std::unordered_set<uint32_t> units;
            uint32_t builtin = 0;
            for (size_t i = 5; i < words.size();)
            {
                const size_t count = words[i] >> 16;
                if (!count || count > words.size() - i)
                    return false;
                const auto op = words[i] & 0xffff;
                if (op == SpvOpDecorate && count == 4 && words[i + 2] == SpvDecorationBuiltIn &&
                    words[i + 3] == SpvBuiltInWorkgroupSize)
                {
                    if (builtin)
                        return false;
                    builtin = words[i + 1];
                }
                if (op == SpvOpConstant && count == 4 && words[i + 3] == 1)
                    units.insert(words[i + 2]);
                if (op == SpvOpConstantComposite && count == 6 && words[i + 2] == builtin)
                    return units.contains(words[i + 3]) && units.contains(words[i + 4]) && units.contains(words[i + 5]);
                if (op == SpvOpFunction)
                    break;
                i += count;
            }
            return !builtin;
        }
    }

	void Shader::ValidateBytecode(const void* data, size_t size)
	{
		if (!data || size < 5 * sizeof(uint32_t) || size % sizeof(uint32_t) != 0 || reinterpret_cast<uintptr_t>(data) % alignof(uint32_t) != 0)
		{
			throw std::invalid_argument("SPIR-V bytecode must be at least five words, word-sized, and uint32-aligned");
		}

		uint32_t magic = 0;
		std::memcpy(&magic, data, sizeof(magic));
		if (magic != 0x07230203u)
		{
			throw std::invalid_argument("Shader bytecode does not contain a SPIR-V header");
		}
	}

	Shader::Shader(Ref<Device> device, const void* data, size_t size, RHI::ShaderStage stage,
				   RHI::ShaderIdentity identity, ShaderReflectionData reflection)
		: m_Device(std::move(device)), m_Stage(stage), m_Identity(identity), m_ReflectionData(std::move(reflection))
	{
		if (!m_Device)
		{
			throw std::invalid_argument("Shader requires an owning device");
		}

		if (!m_Identity || m_Identity.Stage != stage)
		{
			throw std::invalid_argument("Shader requires a valid identity for the requested stage");
		}

        ValidateBytecode(data, size);
        if (stage == RHI::ShaderStage::Compute)
        {
            const auto entry = reflection.EntryPoints.find(stage);
            m_UnitWorkgroup = FixedUnitWorkgroup({static_cast<const uint32_t*>(data), size / sizeof(uint32_t)},
                                                 entry == reflection.EntryPoints.end() ? "main" : entry->second.c_str());
        }

		vk::ShaderModuleCreateInfo createInfo;
		createInfo.setCodeSize(size);
		createInfo.setPCode(reinterpret_cast<const uint32_t*>(data));

		vk::Device vkDevice = m_Device->GetHandle();

		try
		{
			m_Handle = vkDevice.createShaderModule(createInfo);
		}
		catch (const vk::SystemError& e)
		{
			throw std::runtime_error(std::string("Vulkan shader creation failed: ") + e.what());
		}

		OPAL_LOG_DEBUG("Core/Vulkan", "Created Shader: stage='{}' size={}", EnumMapper::MapShaderStage(m_Stage), size);
	}

	Shader::~Shader()
	{
		if (m_Handle)
		{
			m_Device->GetHandle().destroyShaderModule(m_Handle);
		}
	}

	auto Shader::CreateInfo() -> vk::PipelineShaderStageCreateInfo
	{
		vk::ShaderStageFlagBits vkStage = EnumMapper::MapShaderStage(m_Stage);
		vk::PipelineShaderStageCreateInfo createInfo;
		createInfo.setModule(m_Handle);
		createInfo.setStage(vkStage);

		if (m_ReflectionData.EntryPoints.find(m_Stage) != m_ReflectionData.EntryPoints.end())
		{
			createInfo.setPName(m_ReflectionData.EntryPoints[m_Stage].c_str());
		}
		else
		{
			createInfo.setPName("main");
			OPAL_WARN("Core/Vulkan", "Entry point for stage {} not found in reflection data! Defaulting to 'main'.", vkStage);
		}

		return createInfo;
	}
} // namespace Mixture::Vulkan
