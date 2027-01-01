#pragma once

#include "Mixture/Assets/Textures/TextureAsset.hpp"
#include <array>
#include <cstdint>
#include <list>
#include <algorithm>
#include <span>

namespace Mixture
{
	/** Owner-thread RGBA preview cache. Copies only sampled pixels and never retains GPU resources. */
	class ThumbnailCache
	{
	public:
		static constexpr size_t Side = 12;
		using Pixel = std::array<uint8_t, 4>;
		using Image = std::array<Pixel, Side * Side>;

		explicit ThumbnailCache(size_t byteLimit = 64 * sizeof(Image)) : m_Limit(byteLimit / sizeof(Image)) {}

		/** Borrowed until the next mutation. Null when no valid RGBA data is available. */
		const Image* Preview(const TextureAsset& texture, uint64_t revision)
		{
			const auto width = texture.GetWidth(), height = texture.GetHeight();
			if (!m_Limit || !width || !height || !texture.GetData() || texture.GetDataSize() / 4 / width < height)
				return nullptr;
			const auto id = texture.GetID();
			const auto found = std::ranges::find(m_Items, id, &Entry::ID);
			if (found != m_Items.end())
			{
				m_Items.splice(m_Items.begin(), m_Items, found);
				if (m_Items.front().Revision == revision)
					return &m_Items.front().Pixels;
			}
			else
			{
				if (m_Items.size() == m_Limit)
					m_Items.pop_back();
				m_Items.emplace_front();
			}
			auto& item = m_Items.front();
			item.ID = id;
			item.Revision = revision;
			const auto* source = static_cast<const uint8_t*>(texture.GetData());
			for (size_t y = 0; y < Side; ++y)
				for (size_t x = 0; x < Side; ++x)
				{
					const auto offset = (y * height / Side * width + x * width / Side) * 4;
					std::copy_n(source + offset, 4, item.Pixels[y * Side + x].begin());
				}
			return &item.Pixels;
		}

		bool Contains(UUID id) const
		{
			return std::ranges::find(m_Items, id, &Entry::ID) != m_Items.end();
		}

	private:
		struct Entry
		{
			UUID ID = 0;
			uint64_t Revision = 0;
			Image Pixels{};
		};

		size_t m_Limit;
		std::list<Entry> m_Items;
	};
} // namespace Mixture
