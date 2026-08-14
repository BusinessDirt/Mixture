#if defined(OPAL_PLATFORM_DARWIN)
#include "mxpch.hpp"
#include "Platform/Metal/Swapchain.hpp"
#include "Platform/Metal/Device.hpp"

#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#import <Foundation/Foundation.h>
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

namespace Mixture::Metal
{
    Swapchain::Swapchain(Device& device, void* windowHandle, uint32_t width, uint32_t height)
        : m_Device(device), m_WindowHandle(windowHandle), m_Width(width), m_Height(height)
    {
        if (!windowHandle) return;

        GLFWwindow* glfwWindow = static_cast<GLFWwindow*>(windowHandle);
        NSWindow* metalWindow = glfwGetCocoaWindow(glfwWindow);

        int fbWidth = 0, fbHeight = 0;
        glfwGetFramebufferSize(glfwWindow, &fbWidth, &fbHeight);
        if (fbWidth > 0 && fbHeight > 0)
        {
            m_Width = static_cast<uint32_t>(fbWidth);
            m_Height = static_cast<uint32_t>(fbHeight);
        }

        CAMetalLayer* metalLayer = [CAMetalLayer layer];
        metalLayer.device = (__bridge id<MTLDevice>)device.GetHandle();
        metalLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        metalLayer.drawableSize = CGSizeMake(m_Width, m_Height);

        metalWindow.contentView.layer = metalLayer;
        metalWindow.contentView.wantsLayer = YES;

        m_Layer = (__bridge CA::MetalLayer*)metalLayer;
    }

    Swapchain::~Swapchain()
    {
        m_CurrentTexture.reset();
        m_CurrentDrawable = nullptr;
        m_Layer = nullptr;
    }

    void Swapchain::Resize(uint32_t width, uint32_t height)
    {
        if (m_WindowHandle)
        {
            GLFWwindow* glfwWindow = static_cast<GLFWwindow*>(m_WindowHandle);
            int fbWidth = 0, fbHeight = 0;
            glfwGetFramebufferSize(glfwWindow, &fbWidth, &fbHeight);
            if (fbWidth > 0 && fbHeight > 0)
            {
                width = static_cast<uint32_t>(fbWidth);
                height = static_cast<uint32_t>(fbHeight);
            }
        }

        m_Width = width;
        m_Height = height;
        if (m_Layer)
        {
            CAMetalLayer* metalLayer = (__bridge CAMetalLayer*)m_Layer;
            metalLayer.drawableSize = CGSizeMake(width, height);
        }
    }

    RHI::ITexture* Swapchain::AcquireNextTexture()
    {
        if (!m_Layer) return nullptr;

        m_CurrentDrawable = m_Layer->nextDrawable();
        if (!m_CurrentDrawable) return nullptr;

        MTL::Texture* metalTexture = m_CurrentDrawable->texture();
        const uint32_t texWidth = static_cast<uint32_t>(metalTexture->width());
        const uint32_t texHeight = static_cast<uint32_t>(metalTexture->height());
        m_Width = texWidth;
        m_Height = texHeight;

        m_CurrentTexture = CreateScope<Texture>(
            m_Device.shared_from_this(),
            RHI::Format::B8G8R8A8_UNORM,
            metalTexture,
            texWidth,
            texHeight
        );
        return m_CurrentTexture.get();
    }

    void Swapchain::Present()
    {
        if (m_CurrentDrawable)
        {
            id<CAMetalDrawable> drawable = (__bridge id<CAMetalDrawable>)m_CurrentDrawable;
            [drawable present];
            m_CurrentDrawable = nullptr;
        }
    }
}
#endif
