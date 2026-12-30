#include "mxpch.hpp"
#include "Mixture/Render/Graph/RenderGraphResourceCache.hpp"

#include <algorithm>

namespace Mixture
{
	RenderGraphResourceCache::RenderGraphResourceCache(RHI::IGraphicsDevice& device)
		: m_Device(device)
	{
	}

	RenderGraphResourceCache::~RenderGraphResourceCache()
	{
		Clear();
	}

	void RenderGraphResourceCache::BeginFrame(std::optional<uint32_t> completedSlot, Vector<Ref<void>> retained)
	{
		m_FrameActive = false;
        m_RequireUnpinned = false;
		if (!completedSlot)
			throw std::logic_error("Frame slot is still in flight");
		const auto frameIndex = *completedSlot;
		m_Retained[frameIndex] = std::move(retained);
		m_CurrentFrameIndex = frameIndex;
		m_FrameActive = true;
		m_FrameAllocations = 0;

		auto prepareCache = [frameIndex](auto& cache) -> void
		{
			for (auto bucket = cache.begin(); bucket != cache.end();)
			{
				auto& entries = bucket->second;
				std::erase_if(entries, [frameIndex](const auto& entry) -> bool
							  { return entry.FrameIndex == frameIndex && !entry.UsedInLastFrame; });

				for (auto& entry : entries)
				{
					if (entry.FrameIndex == frameIndex)
						entry.UsedInLastFrame = false;
				}

				if (entries.empty())
					bucket = cache.erase(bucket);
				else
					++bucket;
			}
		};

		prepareCache(m_TextureCache);
		prepareCache(m_BufferCache);
	}

	auto RenderGraphResourceCache::GetOrCreateTexture(const RHI::TextureDesc& desc) -> Ref<RHI::ITexture>
	{
		if (!m_FrameActive)
			return nullptr;

		TextureKey key{.Width = desc.Width, .Height = desc.Height, .PixelFormat = desc.PixelFormat, .InitialState = desc.InitialState, .Usage = desc.Usage, .Samples = desc.Samples};
		auto& entries = m_TextureCache[key];
		for (auto& entry : entries)
		{
			if (entry.FrameIndex == m_CurrentFrameIndex && !entry.UsedInLastFrame &&
                (!m_RequireUnpinned || entry.ResourceRef.use_count() == 1))
			{
				entry.UsedInLastFrame = true;
				return entry.ResourceRef;
			}
		}

		auto texture = m_Device.CreateTexture(desc);
		if (texture)
		{
			++m_FrameAllocations;
			entries.push_back({.ResourceRef = texture, .FrameIndex = m_CurrentFrameIndex, .UsedInLastFrame = true});
		}
		return texture;
	}

	auto RenderGraphResourceCache::GetOrCreateBuffer(const RHI::BufferDesc& desc) -> Ref<RHI::IBuffer>
	{
		if (!m_FrameActive)
			return nullptr;

		BufferKey key{.Size = desc.Size, .Usage = desc.Usage};
		auto& entries = m_BufferCache[key];
		for (auto& entry : entries)
		{
			if (entry.FrameIndex == m_CurrentFrameIndex && !entry.UsedInLastFrame &&
                (!m_RequireUnpinned || entry.ResourceRef.use_count() == 1))
			{
				entry.UsedInLastFrame = true;
				return entry.ResourceRef;
			}
		}

		auto buffer = m_Device.CreateBuffer(desc);
		if (buffer)
		{
			++m_FrameAllocations;
			entries.push_back({.ResourceRef = buffer, .FrameIndex = m_CurrentFrameIndex, .UsedInLastFrame = true});
		}
		return buffer;
	}

	void RenderGraphResourceCache::Clear()
	{
		m_Retained.clear();
		m_TextureCache.clear();
		m_BufferCache.clear();
		m_FrameActive = false;
	}
} // namespace Mixture
