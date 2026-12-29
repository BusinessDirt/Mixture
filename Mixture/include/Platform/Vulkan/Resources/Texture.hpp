#pragma once

/**
 * @file Texture.hpp
 * @brief Vulkan implementation of the Texture interface.
 */

#include "Mixture/Core/Base.hpp"
#include "Mixture/Render/RHI/ITexture.hpp"

#include <vulkan/vulkan.hpp>
#include <vma/vk_mem_alloc.h>

namespace Mixture::Vulkan
{
	class Device;

	/**
	 * @brief Vulkan implementation of a GPU texture.
	 *
	 * Handles both standard textures (owned memory) and wrapped external textures (e.g. Swapchain images).
	 */
	class Texture : public RHI::ITexture
	{
	public:
		/**
		 * @brief Constructs a Standard Texture (memory owned by this class).
		 *
		 * @param device Shared ownership of the creating device.
		 * @param spec The texture description.
		 * @param data Optional initial data to upload.
		 */
		Texture(Ref<Device> device, const RHI::TextureDesc& spec, std::span<const std::byte> data = {});

		/**
		 * @brief Constructs a wrapper around an existing Vulkan Image (e.g., Swapchain Image).
		 *
		 * @param device Shared ownership of the creating device.
		 * @param format The image format.
		 * @param image The existing image handle.
		 * @param imageView The existing image view handle.
		 * @param width The width of the image.
		 * @param height The height of the image.
		 */
		Texture(Ref<Device> device, vk::Format format, vk::Image image, vk::ImageView imageView,
				uint32_t width, uint32_t height);

		virtual ~Texture();

		// ITexture Interface
		uint32_t GetWidth() const override
		{
			return m_Width;
		}

		uint32_t GetHeight() const override
		{
			return m_Height;
		}

		uint32_t GetSampleCount() const override
		{
			return m_Samples;
		}

		RHI::Format GetFormat() const override
		{
			return m_Format;
		}

		std::string_view GetDebugName() const override
		{
			return m_DebugName;
		}

		/**
		 * @brief Gets the Vulkan Image handle.
		 *
		 * @return vk::Image The image handle.
		 */
		vk::Image GetImage() const
		{
			return m_Image;
		}

		/**
		 * @brief Gets the Vulkan ImageView handle.
		 *
		 * @return vk::ImageView The image view handle.
		 */
		vk::ImageView GetImageView() const
		{
			return m_ImageView;
		}

		/**
		 * @brief Creates a descriptor image info structure for this texture.
		 *
		 * @return vk::DescriptorImageInfo The descriptor info.
		 */
		vk::DescriptorImageInfo GetDescriptorInfo() const;

        bool CanSample(const Device& device) const
        {
            return m_Device.get() == &device && m_ImageView && m_Sampler &&
                   RHI::HasUsage(m_Usage, RHI::TextureUsage::Sampled);
        }

		/**
		 * @brief Invalidates and releases the texture resources (if owned).
		 */
		void Invalidate();

	private:
		void Release(); // Helper to clean up

	private:
		Ref<Device> m_Device;
		uint32_t m_Width = 0;
		uint32_t m_Height = 0;
		uint32_t m_Samples = 1;
		RHI::Format m_Format;
		RHI::TextureUsage m_Usage = RHI::TextureUsage::None;
		std::string_view m_DebugName;

		// Vulkan Handles
		vk::Image m_Image = nullptr;
		vk::ImageView m_ImageView = nullptr;
		vk::Sampler m_Sampler = nullptr; // Optional: Standard textures usually have a sampler

		// Memory Management
		VmaAllocation m_Allocation = nullptr;
        // Shared only while a staged upload can be replayed or is in flight.
        Ref<VmaAllocation_T> m_UploadDestination;
		bool m_OwnsImage = false; // <--- The Critical Flag
	};

} // namespace Mixture::Vulkan
