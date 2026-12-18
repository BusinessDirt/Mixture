#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Platform/Metal/Resources/Texture.hpp"
#include "Platform/Metal/Device.hpp"
#include "Platform/Metal/EnumMapper.hpp"

namespace Mixture::Metal
{
    Texture::Texture(Ref<Device> device, const RHI::TextureDesc& desc, std::span<const std::byte> initialData)
        : m_Device(device), m_Width(desc.Width), m_Height(desc.Height), m_Format(desc.PixelFormat), m_DebugName(desc.DebugName), m_OwnsTexture(true)
    {
        if (!m_Device || !m_Device->GetHandle())
        {
            OPAL_ERROR("Core/Metal", "Cannot create texture '{}' without a Metal device.", desc.DebugName);
            return;
        }
        MTL::PixelFormat mtlFormat = EnumMapper::MapFormat(desc.PixelFormat);
        const bool depth = RHI::IsDepthFormat(desc.PixelFormat);
        const bool colorTarget = RHI::HasUsage(desc.Usage, RHI::TextureUsage::ColorAttachment);
        const bool depthTarget = RHI::HasUsage(desc.Usage, RHI::TextureUsage::DepthStencilAttachment);
        const bool storage = RHI::HasUsage(desc.Usage, RHI::TextureUsage::Storage);
        if (!RHI::IsTextureUploadValid(desc, initialData) || mtlFormat == MTL::PixelFormatInvalid
            || (depth && (colorTarget || storage || !initialData.empty())) || (!depth && depthTarget))
        {
            OPAL_ERROR("Core/Metal", "Invalid usage or upload for texture '{}'", desc.DebugName);
            return;
        }

        MTL::TextureDescriptor* texDesc = MTL::TextureDescriptor::texture2DDescriptor(mtlFormat, desc.Width, desc.Height, false);
        MTL::TextureUsage usage = MTL::TextureUsageUnknown;
        if (RHI::HasUsage(desc.Usage, RHI::TextureUsage::Sampled)) usage |= MTL::TextureUsageShaderRead;
        if (colorTarget || depthTarget) usage |= MTL::TextureUsageRenderTarget;
        if (storage) usage |= MTL::TextureUsageShaderRead | MTL::TextureUsageShaderWrite;
        texDesc->setUsage(usage);
        texDesc->setHazardTrackingMode(MTL::HazardTrackingModeTracked);
        m_Samples = desc.Samples;
        if (m_Samples > 1)
        {
            texDesc->setTextureType(MTL::TextureType2DMultisample);
            texDesc->setSampleCount(m_Samples);
        }
        if (depth || m_Samples > 1) texDesc->setStorageMode(MTL::StorageModePrivate);
        m_Texture = m_Device->GetHandle()->newTexture(texDesc);
        if (!m_Texture)
        {
            OPAL_ERROR("Core/Metal", "Failed to allocate texture '{}' ({}x{}).", desc.DebugName, desc.Width, desc.Height);
            return;
        }

        if (!initialData.empty() && m_Texture)
        {
            MTL::Region region = MTL::Region(0, 0, desc.Width, desc.Height);
            const size_t bytesPerRow = static_cast<size_t>(desc.Width) * GetFormatStride(desc.PixelFormat);
            m_Texture->replaceRegion(region, 0, initialData.data(), bytesPerRow);
        }
    }

    Texture::Texture(Ref<Device> device, RHI::Format format, MTL::Texture* texture, uint32_t width, uint32_t height)
        : m_Device(device), m_Width(width), m_Height(height), m_Format(format), m_Texture(texture), m_OwnsTexture(false)
    {
    }

    Texture::~Texture()
    {
        if (m_OwnsTexture && m_Texture)
        {
            m_Texture->release();
            m_Texture = nullptr;
        }
    }
}
#endif
