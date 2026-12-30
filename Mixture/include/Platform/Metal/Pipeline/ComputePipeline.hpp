#pragma once

#include "Platform/Metal/Device.hpp"

namespace Mixture::Metal
{
    /** Compute objects and descriptor layout owned by one device. */
    class ComputePipeline final : public RHI::IPipeline
    {
    public:
        bool IsValid() const override { return static_cast<bool>(Handle); }
        const ShaderReflectionData* GetShaderReflectionData() const override { return &Reflection; }

        Ref<Device> Owner;
        ShaderReflectionData Reflection;

        NS::SharedPtr<MTL::ComputePipelineState> Handle;
    };
}
