#pragma once

#include "Platform/Vulkan/Device.hpp"

namespace Mixture::Vulkan
{
    /** Compute objects and descriptor layout owned by one device. */
    class ComputePipeline final : public RHI::IPipeline
    {
    public:
        bool IsValid() const override { return static_cast<bool>(Handle); }
        const ShaderReflectionData* GetShaderReflectionData() const override { return &Reflection; }

        Ref<Device> Owner;
        ShaderReflectionData Reflection;

        vk::UniqueDescriptorSetLayout Set;
        vk::UniquePipelineLayout Layout;
        vk::UniquePipeline Handle;
    };
}
