#pragma once

#include "Mixture/Render/RHI/IGraphicsContext.hpp"
#include <gtest/gtest.h>
#include <stdexcept>

namespace Mixture::Tests
{
    /** A discarded list must never record into a new user of the same slot. */
    template<typename NativeHandle>
    void CheckAbandonedList(RHI::IGraphicsContext& context, NativeHandle nativeHandle)
    {
        auto frame = context.Acquire();
        ASSERT_TRUE(frame);
        auto stale = context.GetCommandBuffer();
        stale->Begin();
        frame.reset();

        RHI::TextureDesc desc;
        desc.Width = desc.Height = 4;
        desc.Usage = RHI::TextureUsage::ColorAttachment;
        auto target = context.GetDevice().CreateTexture(desc, {});
        ASSERT_TRUE(target);
        RHI::RenderingInfo pass;
        pass.ColorAttachments.emplace_back().Image = target.get();
        pass.RenderAreaWidth = pass.RenderAreaHeight = 4;

        auto reused = context.GetCommandBuffer();
        reused->Begin();
        ASSERT_THROW(nativeHandle(*stale), std::logic_error);
        EXPECT_THROW(stale->BeginRendering(pass), std::logic_error);
        EXPECT_THROW(stale->SetViewport(0, 0, 4, 4), std::logic_error);
        EXPECT_THROW(stale->EndRendering(), std::logic_error);
        EXPECT_THROW(stale->Draw(3, 1, 0, 0), std::logic_error);
        reused->End();
    }
}
