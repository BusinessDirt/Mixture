#include "mxpch.hpp"
#include "Mixture/Render/Material.hpp"

#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include <utility>

namespace Mixture
{
	Ref<const TextureAsset> Material::DefaultTexture()
    {
        static const auto white = CreateRef<TextureAsset>(UUID(0), "White", 1, 1,
            RHI::Format::R8G8B8A8_UNORM, Vector<uint8_t>{255, 255, 255, 255});
        return white;
    }

    Material::Material(const std::string& name, UUID id)
		: m_Name(name), m_ID(id)
	{
	}

	auto Material::Create(const std::string& name, UUID id) -> Ref<Material>
	{
		return CreateRef<Material>(name, id);
	}

	auto Material::GetUniformBuffer(RHI::IGraphicsDevice& device, uint32_t frameIndex) -> RHI::IBuffer*
	{
		const auto slot = frameIndex % FramesInFlight;
		auto& buffer = m_UniformBuffers[slot];
		if (buffer && m_BufferVersions[slot] == m_DataVersion)
			return buffer.get();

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
} // namespace Mixture
