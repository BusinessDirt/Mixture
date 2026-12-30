#pragma once

#include "Mixture/Render/RHI/ITexture.hpp"
#include "Mixture/Render/RHI/ShaderDefinitions.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>

namespace Mixture::RHI
{
    /** Application-thread handle local to one MaterialTable. */
    struct MaterialHandle
    {
        uint32_t Slot;
        uint64_t Generation;
    };

    /** Immutable sampled images and their backend-owned samplers. Draws borrow
     * this page. Retain the snapshot in the graph until the last GPU use. */
    class MaterialSnapshot
    {
        friend class MaterialTable;
        struct Page
        {
            Vector<Ref<ITexture>> Images;
            uint32_t Index;
            bool Indexed;
        };
        Ref<Page> m_Page;
        uint32_t m_Index = 0;

    public:
        MaterialMode Mode(bool supportsIndexing) const
        {
            if (!m_Page)
                return MaterialMode::None;
            return supportsIndexing && m_Page->Indexed ? MaterialMode::Indexed : MaterialMode::Conventional;
        }

        explicit operator bool() const { return bool(m_Page); }
        uint32_t Index() const { return m_Index; }
        /** Select a different declared albedo for another draw, reusing the indexed page. */
        MaterialSnapshot Select(uint32_t index) const
        {
            if (index >= Images().size())
                throw std::invalid_argument("Undeclared material index");
            auto copy = *this;
            copy.m_Index = index;
            return copy;
        }
        ITexture* Selected() const { return m_Page ? m_Page->Images[Index()].get() : nullptr; }
        std::span<const Ref<ITexture>> Images() const
        {
            return m_Page ? std::span<const Ref<ITexture>>(m_Page->Images) : std::span<const Ref<ITexture>>{};
        }
        Ref<void> Retain() const { return m_Page; }
    };

    /** Application-thread publisher. Slots beyond the indexed budget use the
     * conventional shader. Expired slots may be recycled only after all pins drop. */
    class MaterialTable
    {
        using Page = MaterialSnapshot::Page;
        struct Slot
        {
            uint64_t Generation = 0;
            Ref<Page> Active;
            std::weak_ptr<Page> Pins;
        };
        uint32_t m_Capacity;
        Vector<Slot> m_Slots;

    public:
        explicit MaterialTable(uint32_t indexedCapacity) : m_Capacity(indexedCapacity) {}

        /** Reject undeclared indices and invalid pages before changing any slot. */
        MaterialHandle Publish(Vector<Ref<ITexture>> images, uint32_t index)
        {
            if (index >= images.size() || std::ranges::any_of(images, [](const auto& image)
                { return !image || image->GetSampleCount() != 1 || !IsBlendable(image->GetFormat()); }))
                throw std::invalid_argument("Invalid sampled material image or index");
            const auto it = std::ranges::find_if(m_Slots, [](const Slot& slot)
                { return slot.Pins.expired() && slot.Generation != std::numeric_limits<uint64_t>::max(); });
            const auto position = static_cast<size_t>(it - m_Slots.begin());
            if (position >= std::numeric_limits<uint32_t>::max())
                throw std::overflow_error("Material table exhausted");
            if (it == m_Slots.end())
                m_Slots.emplace_back();
            auto& slot = m_Slots[position];
            const bool indexed = position < m_Capacity && images.size() <= MaterialPageSize;
            slot.Active = CreateRef<Page>(Page{std::move(images), index, indexed});
            slot.Pins = slot.Active;
            return {static_cast<uint32_t>(position), ++slot.Generation};
        }

        /** Throws on stale handles, even when old recordings still own the page. */
        MaterialSnapshot Pin(MaterialHandle handle) const
        {
            if (handle.Slot >= m_Slots.size() || m_Slots[handle.Slot].Generation != handle.Generation ||
                !m_Slots[handle.Slot].Active)
                throw std::invalid_argument("Stale material handle");
            MaterialSnapshot result;
            result.m_Page = m_Slots[handle.Slot].Active;
            result.m_Index = result.m_Page->Index;
            return result;
        }

        void Remove(MaterialHandle handle)
        {
            Pin(handle);
            m_Slots[handle.Slot].Active.reset();
        }

        MaterialHandle Replace(MaterialHandle handle, Vector<Ref<ITexture>> images, uint32_t index)
        {
            Pin(handle);
            const auto replacement = Publish(std::move(images), index);
            m_Slots[handle.Slot].Active.reset();
            return replacement;
        }
    };
}
