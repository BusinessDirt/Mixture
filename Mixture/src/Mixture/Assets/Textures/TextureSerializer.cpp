#include "mxpch.hpp"
#include "Mixture/Assets/Textures/TextureSerializer.hpp"
#include "Mixture/Assets/Textures/TextureAsset.hpp"

#include <stb_image.h>
#include <limits>
#include <memory>

namespace Mixture
{
    size_t TextureSerializer::DecodedBytes(const Vector<char>& data, const std::filesystem::path& path)
    {
        if (data.empty() || data.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
        {
            OPAL_ERROR("AssetManager", "Texture '{}' has invalid input size ({} bytes)", path.string(), data.size());
            return 0;
        }
        int width, height, channels;
        if (!stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(data.data()),
                                   static_cast<int>(data.size()), &width, &height, &channels))
        {
            OPAL_ERROR("AssetManager", "Cannot read texture header '{}': {}", path.string(), stbi_failure_reason());
            return 0;
        }
        if (width <= 0 || height <= 0 || width > std::numeric_limits<int>::max() / 4 / height)
        {
            OPAL_ERROR("AssetManager", "Invalid RGBA dimensions for texture '{}': {}x{}", path.string(), width, height);
            return 0;
        }
        return static_cast<size_t>(width) * height * 4;
    }

    auto TextureSerializer::Load(const Vector<char>& data, const AssetMetadata& metadata) -> Ref<IAsset>
    {
        const auto expected = DecodedBytes(data, metadata.FilePath);
        if (!expected)
            return nullptr;
		int width, height, channels;
		// Force 4 channels (RGBA) for consistency
		stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(data.data()),
												static_cast<int>(data.size()),
												&width, &height, &channels, 4);

		if (!pixels)
		{
			OPAL_ERROR("AssetManager", "Failed to decode texture '{}': {}", metadata.FilePath.string(), stbi_failure_reason());
			return nullptr;
		}

        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> owner(pixels, stbi_image_free);
        if (width <= 0 || height <= 0 || width > std::numeric_limits<int>::max() / 4 / height ||
            static_cast<size_t>(width) * height * 4 != expected)
        {
            OPAL_ERROR("AssetManager", "Decoded texture '{}' dimensions {}x{} disagree with {} expected RGBA bytes",
                       metadata.FilePath.string(), width, height, expected);
            return nullptr;
        }
        Vector<uint8_t> textureData(pixels, pixels + expected);

		// Name from filename
		std::string name = metadata.FilePath.filename().string();

		return CreateRef<TextureAsset>(metadata.ID, name, static_cast<uint32_t>(width), static_cast<uint32_t>(height), RHI::Format::R8G8B8A8_UNORM, std::move(textureData));
	}
} // namespace Mixture
