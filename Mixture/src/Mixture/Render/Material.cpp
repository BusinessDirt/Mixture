#include "mxpch.hpp"
#include "Mixture/Render/Material.hpp"

namespace Mixture
{
    Material::Material(const std::string& name, UUID id)
        : m_Name(name), m_ID(id)
    {
    }

    Ref<Material> Material::Create(const std::string& name, UUID id)
    {
        return CreateRef<Material>(name, id);
    }
    RHI::IBuffer* Material::GetUniformBuffer(RHI::IGraphicsDevice& device, uint32_t frameIndex)
    {
        const auto slot = frameIndex % FramesInFlight;
        auto& buffer = m_UniformBuffers[slot];
        if (buffer && m_BufferVersions[slot] == m_DataVersion) return buffer.get();

        m_DebugName = m_Name + "_UBO";
        RHI::BufferDesc desc;
        desc.Size = sizeof(MaterialData);
        desc.Usage = RHI::BufferUsage::Uniform;
        desc.DebugName = m_DebugName.c_str();
        auto next = device.CreateBuffer(desc, std::as_bytes(std::span(&m_Data, 1)));
        if (next)
        {
            buffer = std::move(next);
            m_BufferVersions[slot] = m_DataVersion;
        }
        return buffer.get();
    }
}
