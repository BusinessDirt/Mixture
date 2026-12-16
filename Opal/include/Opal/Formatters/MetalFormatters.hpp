#pragma once
#if defined(OPAL_PLATFORM_DARWIN)

/**
 * @file MetalFormatters.hpp
 * @brief String conversion and fmt/spdlog formatters for Apple Metal and Foundation types.
 */

#include <Foundation/Foundation.hpp>
#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>

#include <concepts>
#include <string>
#include <string_view>
#include <spdlog/fmt/fmt.h>

namespace MTL
{
    inline std::string_view to_string(MTL::PixelFormat format)
    {
        switch (format)
        {
            case MTL::PixelFormatInvalid: return "Invalid";
            case MTL::PixelFormatA8Unorm: return "A8Unorm";
            case MTL::PixelFormatR8Unorm: return "R8Unorm";
            case MTL::PixelFormatR8Unorm_sRGB: return "R8Unorm_sRGB";
            case MTL::PixelFormatR8Snorm: return "R8Snorm";
            case MTL::PixelFormatR8Uint: return "R8Uint";
            case MTL::PixelFormatR8Sint: return "R8Sint";
            case MTL::PixelFormatR16Unorm: return "R16Unorm";
            case MTL::PixelFormatR16Snorm: return "R16Snorm";
            case MTL::PixelFormatR16Uint: return "R16Uint";
            case MTL::PixelFormatR16Sint: return "R16Sint";
            case MTL::PixelFormatR16Float: return "R16Float";
            case MTL::PixelFormatRG8Unorm: return "RG8Unorm";
            case MTL::PixelFormatRG8Unorm_sRGB: return "RG8Unorm_sRGB";
            case MTL::PixelFormatRG8Snorm: return "RG8Snorm";
            case MTL::PixelFormatRG8Uint: return "RG8Uint";
            case MTL::PixelFormatRG8Sint: return "RG8Sint";
            case MTL::PixelFormatB5G6R5Unorm: return "B5G6R5Unorm";
            case MTL::PixelFormatA1BGR5Unorm: return "A1BGR5Unorm";
            case MTL::PixelFormatABGR4Unorm: return "ABGR4Unorm";
            case MTL::PixelFormatBGR5A1Unorm: return "BGR5A1Unorm";
            case MTL::PixelFormatR32Uint: return "R32Uint";
            case MTL::PixelFormatR32Sint: return "R32Sint";
            case MTL::PixelFormatR32Float: return "R32Float";
            case MTL::PixelFormatRG16Unorm: return "RG16Unorm";
            case MTL::PixelFormatRG16Snorm: return "RG16Snorm";
            case MTL::PixelFormatRG16Uint: return "RG16Uint";
            case MTL::PixelFormatRG16Sint: return "RG16Sint";
            case MTL::PixelFormatRG16Float: return "RG16Float";
            case MTL::PixelFormatRGBA8Unorm: return "RGBA8Unorm";
            case MTL::PixelFormatRGBA8Unorm_sRGB: return "RGBA8Unorm_sRGB";
            case MTL::PixelFormatRGBA8Snorm: return "RGBA8Snorm";
            case MTL::PixelFormatRGBA8Uint: return "RGBA8Uint";
            case MTL::PixelFormatRGBA8Sint: return "RGBA8Sint";
            case MTL::PixelFormatBGRA8Unorm: return "BGRA8Unorm";
            case MTL::PixelFormatBGRA8Unorm_sRGB: return "BGRA8Unorm_sRGB";
            case MTL::PixelFormatRGB10A2Unorm: return "RGB10A2Unorm";
            case MTL::PixelFormatRGB10A2Uint: return "RGB10A2Uint";
            case MTL::PixelFormatRG11B10Float: return "RG11B10Float";
            case MTL::PixelFormatRGB9E5Float: return "RGB9E5Float";
            case MTL::PixelFormatBGR10A2Unorm: return "BGR10A2Unorm";
            case MTL::PixelFormatRG32Uint: return "RG32Uint";
            case MTL::PixelFormatRG32Sint: return "RG32Sint";
            case MTL::PixelFormatRG32Float: return "RG32Float";
            case MTL::PixelFormatRGBA16Unorm: return "RGBA16Unorm";
            case MTL::PixelFormatRGBA16Snorm: return "RGBA16Snorm";
            case MTL::PixelFormatRGBA16Uint: return "RGBA16Uint";
            case MTL::PixelFormatRGBA16Sint: return "RGBA16Sint";
            case MTL::PixelFormatRGBA16Float: return "RGBA16Float";
            case MTL::PixelFormatRGBA32Uint: return "RGBA32Uint";
            case MTL::PixelFormatRGBA32Sint: return "RGBA32Sint";
            case MTL::PixelFormatRGBA32Float: return "RGBA32Float";
            case MTL::PixelFormatDepth16Unorm: return "Depth16Unorm";
            case MTL::PixelFormatDepth32Float: return "Depth32Float";
            case MTL::PixelFormatStencil8: return "Stencil8";
            case MTL::PixelFormatDepth24Unorm_Stencil8: return "Depth24Unorm_Stencil8";
            case MTL::PixelFormatDepth32Float_Stencil8: return "Depth32Float_Stencil8";
            case MTL::PixelFormatBC1_RGBA: return "BC1_RGBA";
            case MTL::PixelFormatBC1_RGBA_sRGB: return "BC1_RGBA_sRGB";
            case MTL::PixelFormatBC2_RGBA: return "BC2_RGBA";
            case MTL::PixelFormatBC2_RGBA_sRGB: return "BC2_RGBA_sRGB";
            case MTL::PixelFormatBC3_RGBA: return "BC3_RGBA";
            case MTL::PixelFormatBC3_RGBA_sRGB: return "BC3_RGBA_sRGB";
            case MTL::PixelFormatBC4_RUnorm: return "BC4_RUnorm";
            case MTL::PixelFormatBC4_RSnorm: return "BC4_RSnorm";
            case MTL::PixelFormatBC5_RGUnorm: return "BC5_RGUnorm";
            case MTL::PixelFormatBC5_RGSnorm: return "BC5_RGSnorm";
            case MTL::PixelFormatBC6H_RGBFloat: return "BC6H_RGBFloat";
            case MTL::PixelFormatBC6H_RGBUfloat: return "BC6H_RGBUfloat";
            case MTL::PixelFormatBC7_RGBAUnorm: return "BC7_RGBAUnorm";
            case MTL::PixelFormatBC7_RGBAUnorm_sRGB: return "BC7_RGBAUnorm_sRGB";
            default: return "Unknown PixelFormat";
        }
    }

    inline std::string_view to_string(MTL::PrimitiveType type)
    {
        switch (type)
        {
            case MTL::PrimitiveTypePoint: return "Point";
            case MTL::PrimitiveTypeLine: return "Line";
            case MTL::PrimitiveTypeLineStrip: return "LineStrip";
            case MTL::PrimitiveTypeTriangle: return "Triangle";
            case MTL::PrimitiveTypeTriangleStrip: return "TriangleStrip";
            default: return "Unknown PrimitiveType";
        }
    }

    inline std::string_view to_string(MTL::CullMode mode)
    {
        switch (mode)
        {
            case MTL::CullModeNone: return "None";
            case MTL::CullModeFront: return "Front";
            case MTL::CullModeBack: return "Back";
            default: return "Unknown CullMode";
        }
    }

    inline std::string_view to_string(MTL::Winding winding)
    {
        switch (winding)
        {
            case MTL::WindingClockwise: return "Clockwise";
            case MTL::WindingCounterClockwise: return "CounterClockwise";
            default: return "Unknown Winding";
        }
    }

    inline std::string_view to_string(MTL::TriangleFillMode mode)
    {
        switch (mode)
        {
            case MTL::TriangleFillModeFill: return "Fill";
            case MTL::TriangleFillModeLines: return "Lines";
            default: return "Unknown TriangleFillMode";
        }
    }

    inline std::string_view to_string(MTL::DepthClipMode mode)
    {
        switch (mode)
        {
            case MTL::DepthClipModeClip: return "Clip";
            case MTL::DepthClipModeClamp: return "Clamp";
            default: return "Unknown DepthClipMode";
        }
    }

    inline std::string_view to_string(MTL::CompareFunction func)
    {
        switch (func)
        {
            case MTL::CompareFunctionNever: return "Never";
            case MTL::CompareFunctionLess: return "Less";
            case MTL::CompareFunctionEqual: return "Equal";
            case MTL::CompareFunctionLessEqual: return "LessEqual";
            case MTL::CompareFunctionGreater: return "Greater";
            case MTL::CompareFunctionNotEqual: return "NotEqual";
            case MTL::CompareFunctionGreaterEqual: return "GreaterEqual";
            case MTL::CompareFunctionAlways: return "Always";
            default: return "Unknown CompareFunction";
        }
    }

    inline std::string_view to_string(MTL::LoadAction action)
    {
        switch (action)
        {
            case MTL::LoadActionDontCare: return "DontCare";
            case MTL::LoadActionLoad: return "Load";
            case MTL::LoadActionClear: return "Clear";
            default: return "Unknown LoadAction";
        }
    }

    inline std::string_view to_string(MTL::StoreAction action)
    {
        switch (action)
        {
            case MTL::StoreActionDontCare: return "DontCare";
            case MTL::StoreActionStore: return "Store";
            case MTL::StoreActionMultisampleResolve: return "MultisampleResolve";
            case MTL::StoreActionStoreAndMultisampleResolve: return "StoreAndMultisampleResolve";
            case MTL::StoreActionUnknown: return "Unknown";
            default: return "Unknown StoreAction";
        }
    }

    inline std::string_view to_string(MTL::BlendOperation op)
    {
        switch (op)
        {
            case MTL::BlendOperationAdd: return "Add";
            case MTL::BlendOperationSubtract: return "Subtract";
            case MTL::BlendOperationReverseSubtract: return "ReverseSubtract";
            case MTL::BlendOperationMin: return "Min";
            case MTL::BlendOperationMax: return "Max";
            default: return "Unknown BlendOperation";
        }
    }

    inline std::string_view to_string(MTL::BlendFactor factor)
    {
        switch (factor)
        {
            case MTL::BlendFactorZero: return "Zero";
            case MTL::BlendFactorOne: return "One";
            case MTL::BlendFactorSourceColor: return "SourceColor";
            case MTL::BlendFactorOneMinusSourceColor: return "OneMinusSourceColor";
            case MTL::BlendFactorSourceAlpha: return "SourceAlpha";
            case MTL::BlendFactorOneMinusSourceAlpha: return "OneMinusSourceAlpha";
            case MTL::BlendFactorDestinationColor: return "DestinationColor";
            case MTL::BlendFactorOneMinusDestinationColor: return "OneMinusDestinationColor";
            case MTL::BlendFactorDestinationAlpha: return "DestinationAlpha";
            case MTL::BlendFactorOneMinusDestinationAlpha: return "OneMinusDestinationAlpha";
            case MTL::BlendFactorSourceAlphaSaturated: return "SourceAlphaSaturated";
            case MTL::BlendFactorBlendColor: return "BlendColor";
            case MTL::BlendFactorOneMinusBlendColor: return "OneMinusBlendColor";
            case MTL::BlendFactorBlendAlpha: return "BlendAlpha";
            case MTL::BlendFactorOneMinusBlendAlpha: return "OneMinusBlendAlpha";
            default: return "Unknown BlendFactor";
        }
    }

    inline std::string ColorWriteMaskToString(MTL::ColorWriteMask mask)
    {
        if (mask == MTL::ColorWriteMaskNone) return "None";
        if (mask == MTL::ColorWriteMaskAll) return "All";
        std::string result;
        if (mask & MTL::ColorWriteMaskRed) result += "Red | ";
        if (mask & MTL::ColorWriteMaskGreen) result += "Green | ";
        if (mask & MTL::ColorWriteMaskBlue) result += "Blue | ";
        if (mask & MTL::ColorWriteMaskAlpha) result += "Alpha | ";
        if (!result.empty() && result.ends_with(" | ")) result.resize(result.size() - 3);
        return result;
    }

    inline std::string_view to_string(MTL::StencilOperation op)
    {
        switch (op)
        {
            case MTL::StencilOperationKeep: return "Keep";
            case MTL::StencilOperationZero: return "Zero";
            case MTL::StencilOperationReplace: return "Replace";
            case MTL::StencilOperationIncrementClamp: return "IncrementClamp";
            case MTL::StencilOperationDecrementClamp: return "DecrementClamp";
            case MTL::StencilOperationInvert: return "Invert";
            case MTL::StencilOperationIncrementWrap: return "IncrementWrap";
            case MTL::StencilOperationDecrementWrap: return "DecrementWrap";
            default: return "Unknown StencilOperation";
        }
    }

    inline std::string_view to_string(MTL::TextureType type)
    {
        switch (type)
        {
            case MTL::TextureType1D: return "1D";
            case MTL::TextureType1DArray: return "1DArray";
            case MTL::TextureType2D: return "2D";
            case MTL::TextureType2DArray: return "2DArray";
            case MTL::TextureType2DMultisample: return "2DMultisample";
            case MTL::TextureTypeCube: return "Cube";
            case MTL::TextureTypeCubeArray: return "CubeArray";
            case MTL::TextureType3D: return "3D";
            case MTL::TextureType2DMultisampleArray: return "2DMultisampleArray";
            case MTL::TextureTypeTextureBuffer: return "TextureBuffer";
            default: return "Unknown TextureType";
        }
    }

    inline std::string TextureUsageToString(MTL::TextureUsage usage)
    {
        if (usage == MTL::TextureUsageUnknown) return "Unknown";
        std::string result;
        if (usage & MTL::TextureUsageShaderRead) result += "ShaderRead | ";
        if (usage & MTL::TextureUsageShaderWrite) result += "ShaderWrite | ";
        if (usage & MTL::TextureUsageRenderTarget) result += "RenderTarget | ";
        if (usage & MTL::TextureUsagePixelFormatView) result += "PixelFormatView | ";
        if (!result.empty() && result.ends_with(" | ")) result.resize(result.size() - 3);
        return result;
    }

    inline std::string_view to_string(MTL::StorageMode mode)
    {
        switch (mode)
        {
            case MTL::StorageModeShared: return "Shared";
            case MTL::StorageModeManaged: return "Managed";
            case MTL::StorageModePrivate: return "Private";
            case MTL::StorageModeMemoryless: return "Memoryless";
            default: return "Unknown StorageMode";
        }
    }

    inline std::string_view to_string(MTL::CPUCacheMode mode)
    {
        switch (mode)
        {
            case MTL::CPUCacheModeDefaultCache: return "DefaultCache";
            case MTL::CPUCacheModeWriteCombined: return "WriteCombined";
            default: return "Unknown CPUCacheMode";
        }
    }

    inline std::string_view to_string(MTL::HazardTrackingMode mode)
    {
        switch (mode)
        {
            case MTL::HazardTrackingModeDefault: return "Default";
            case MTL::HazardTrackingModeUntracked: return "Untracked";
            case MTL::HazardTrackingModeTracked: return "Tracked";
            default: return "Unknown HazardTrackingMode";
        }
    }

    inline std::string ResourceOptionsToString(MTL::ResourceOptions options)
    {
        auto storage = static_cast<MTL::StorageMode>((options >> 4) & 0xF);
        auto cpuCache = static_cast<MTL::CPUCacheMode>(options & 0xF);
        auto hazard = static_cast<MTL::HazardTrackingMode>((options >> 8) & 0x3);

        return fmt::format("{} | {} | {}", to_string(storage), to_string(cpuCache), to_string(hazard));
    }

    inline std::string_view to_string(MTL::IndexType type)
    {
        switch (type)
        {
            case MTL::IndexTypeUInt16: return "UInt16";
            case MTL::IndexTypeUInt32: return "UInt32";
            default: return "Unknown IndexType";
        }
    }

    inline std::string_view to_string(MTL::VertexFormat format)
    {
        switch (format)
        {
            case MTL::VertexFormatInvalid: return "Invalid";
            case MTL::VertexFormatUChar2: return "UChar2";
            case MTL::VertexFormatUChar3: return "UChar3";
            case MTL::VertexFormatUChar4: return "UChar4";
            case MTL::VertexFormatChar2: return "Char2";
            case MTL::VertexFormatChar3: return "Char3";
            case MTL::VertexFormatChar4: return "Char4";
            case MTL::VertexFormatUChar2Normalized: return "UChar2Normalized";
            case MTL::VertexFormatUChar3Normalized: return "UChar3Normalized";
            case MTL::VertexFormatUChar4Normalized: return "UChar4Normalized";
            case MTL::VertexFormatChar2Normalized: return "Char2Normalized";
            case MTL::VertexFormatChar3Normalized: return "Char3Normalized";
            case MTL::VertexFormatChar4Normalized: return "Char4Normalized";
            case MTL::VertexFormatUShort2: return "UShort2";
            case MTL::VertexFormatUShort3: return "UShort3";
            case MTL::VertexFormatUShort4: return "UShort4";
            case MTL::VertexFormatShort2: return "Short2";
            case MTL::VertexFormatShort3: return "Short3";
            case MTL::VertexFormatShort4: return "Short4";
            case MTL::VertexFormatUShort2Normalized: return "UShort2Normalized";
            case MTL::VertexFormatUShort3Normalized: return "UShort3Normalized";
            case MTL::VertexFormatUShort4Normalized: return "UShort4Normalized";
            case MTL::VertexFormatShort2Normalized: return "Short2Normalized";
            case MTL::VertexFormatShort3Normalized: return "Short3Normalized";
            case MTL::VertexFormatShort4Normalized: return "Short4Normalized";
            case MTL::VertexFormatHalf2: return "Half2";
            case MTL::VertexFormatHalf3: return "Half3";
            case MTL::VertexFormatHalf4: return "Half4";
            case MTL::VertexFormatFloat: return "Float";
            case MTL::VertexFormatFloat2: return "Float2";
            case MTL::VertexFormatFloat3: return "Float3";
            case MTL::VertexFormatFloat4: return "Float4";
            case MTL::VertexFormatInt: return "Int";
            case MTL::VertexFormatInt2: return "Int2";
            case MTL::VertexFormatInt3: return "Int3";
            case MTL::VertexFormatInt4: return "Int4";
            case MTL::VertexFormatUInt: return "UInt";
            case MTL::VertexFormatUInt2: return "UInt2";
            case MTL::VertexFormatUInt3: return "UInt3";
            case MTL::VertexFormatUInt4: return "UInt4";
            default: return "Unknown VertexFormat";
        }
    }

    inline std::string_view to_string(MTL::VertexStepFunction func)
    {
        switch (func)
        {
            case MTL::VertexStepFunctionConstant: return "Constant";
            case MTL::VertexStepFunctionPerVertex: return "PerVertex";
            case MTL::VertexStepFunctionPerInstance: return "PerInstance";
            case MTL::VertexStepFunctionPerPatch: return "PerPatch";
            case MTL::VertexStepFunctionPerPatchControlPoint: return "PerPatchControlPoint";
            default: return "Unknown VertexStepFunction";
        }
    }

    inline std::string_view to_string(MTL::SamplerMinMagFilter filter)
    {
        switch (filter)
        {
            case MTL::SamplerMinMagFilterNearest: return "Nearest";
            case MTL::SamplerMinMagFilterLinear: return "Linear";
            default: return "Unknown SamplerMinMagFilter";
        }
    }

    inline std::string_view to_string(MTL::SamplerMipFilter filter)
    {
        switch (filter)
        {
            case MTL::SamplerMipFilterNotMipmapped: return "NotMipmapped";
            case MTL::SamplerMipFilterNearest: return "Nearest";
            case MTL::SamplerMipFilterLinear: return "Linear";
            default: return "Unknown SamplerMipFilter";
        }
    }

    inline std::string_view to_string(MTL::SamplerAddressMode mode)
    {
        switch (mode)
        {
            case MTL::SamplerAddressModeClampToEdge: return "ClampToEdge";
            case MTL::SamplerAddressModeMirrorClampToEdge: return "MirrorClampToEdge";
            case MTL::SamplerAddressModeRepeat: return "Repeat";
            case MTL::SamplerAddressModeMirrorRepeat: return "MirrorRepeat";
            case MTL::SamplerAddressModeClampToZero: return "ClampToZero";
            case MTL::SamplerAddressModeClampToBorderColor: return "ClampToBorderColor";
            default: return "Unknown SamplerAddressMode";
        }
    }

    inline std::string_view to_string(MTL::PrimitiveTopologyClass cls)
    {
        switch (cls)
        {
            case MTL::PrimitiveTopologyClassUnspecified: return "Unspecified";
            case MTL::PrimitiveTopologyClassPoint: return "Point";
            case MTL::PrimitiveTopologyClassLine: return "Line";
            case MTL::PrimitiveTopologyClassTriangle: return "Triangle";
            default: return "Unknown PrimitiveTopologyClass";
        }
    }

    inline std::string_view to_string(MTL::CommandBufferStatus status)
    {
        switch (status)
        {
            case MTL::CommandBufferStatusNotEnqueued: return "NotEnqueued";
            case MTL::CommandBufferStatusEnqueued: return "Enqueued";
            case MTL::CommandBufferStatusCommitted: return "Committed";
            case MTL::CommandBufferStatusScheduled: return "Scheduled";
            case MTL::CommandBufferStatusCompleted: return "Completed";
            case MTL::CommandBufferStatusError: return "Error";
            default: return "Unknown CommandBufferStatus";
        }
    }

    inline std::string_view to_string(MTL::CommandBufferError error)
    {
        switch (error)
        {
            case MTL::CommandBufferErrorNone: return "None";
            case MTL::CommandBufferErrorInternal: return "Internal";
            case MTL::CommandBufferErrorTimeout: return "Timeout";
            case MTL::CommandBufferErrorPageFault: return "PageFault";
            case MTL::CommandBufferErrorBlacklisted: return "Blacklisted";
            case MTL::CommandBufferErrorNotPermitted: return "NotPermitted";
            case MTL::CommandBufferErrorOutOfMemory: return "OutOfMemory";
            case MTL::CommandBufferErrorInvalidResource: return "InvalidResource";
            case MTL::CommandBufferErrorMemoryless: return "Memoryless";
            case MTL::CommandBufferErrorDeviceRemoved: return "DeviceRemoved";
            default: return "Unknown CommandBufferError";
        }
    }

    inline std::string to_string(const MTL::Size& size)
    {
        return fmt::format("({}, {}, {})", size.width, size.height, size.depth);
    }

    inline std::string to_string(const MTL::Origin& origin)
    {
        return fmt::format("({}, {}, {})", origin.x, origin.y, origin.z);
    }

    inline std::string to_string(const MTL::Region& region)
    {
        return fmt::format("Region(origin: {}, size: {})", to_string(region.origin), to_string(region.size));
    }

    inline std::string to_string(const MTL::Viewport& vp)
    {
        return fmt::format("Viewport(origin: ({:.2f}, {:.2f}), size: ({:.2f}, {:.2f}), depth: [{:.2f}, {:.2f}])",
            vp.originX, vp.originY, vp.width, vp.height, vp.znear, vp.zfar);
    }

    inline std::string to_string(const MTL::ScissorRect& rect)
    {
        return fmt::format("ScissorRect(x: {}, y: {}, width: {}, height: {})", rect.x, rect.y, rect.width, rect.height);
    }

    inline std::string to_string(const MTL::ClearColor& cc)
    {
        return fmt::format("ClearColor({:.3f}, {:.3f}, {:.3f}, {:.3f})", cc.red, cc.green, cc.blue, cc.alpha);
    }
}

namespace NS
{
    inline std::string to_string(const NS::String* str)
    {
        if (!str) return "null";
        const char* utf8 = str->utf8String();
        return utf8 ? std::string(utf8) : "";
    }

    inline std::string to_string(const NS::String& str)
    {
        const char* utf8 = str.utf8String();
        return utf8 ? std::string(utf8) : "";
    }

    inline std::string to_string(const NS::Error* error)
    {
        if (!error) return "null";
        const char* domain = error->domain() ? error->domain()->utf8String() : "unknown";
        const char* desc = error->localizedDescription() ? error->localizedDescription()->utf8String() : "unknown error";
        return fmt::format("Error(domain: '{}', code: {}, description: '{}')", domain ? domain : "", error->code(), desc ? desc : "");
    }

    inline std::string to_string(const NS::Error& error)
    {
        return to_string(&error);
    }

    inline std::string to_string(const NS::Range& range)
    {
        return fmt::format("Range(location: {}, length: {})", range.location, range.length);
    }
}

namespace fmt
{
    /**
     * @brief Concept to check if MTL::to_string(T) exists for a given type.
     */
    template<typename T>
    concept HasMtlToString = requires(T t)
    {
        { MTL::to_string(t) } -> std::convertible_to<std::string_view>;
    };

    /**
     * @brief Formatter for Metal types that support MTL::to_string.
     */
    template <HasMtlToString T>
    struct formatter<T> : formatter<std::string_view>
    {
        auto format(const T& value, format_context& ctx) const -> decltype(ctx.out())
        {
            return fmt::format_to(ctx.out(), "{}", MTL::to_string(value));
        }
    };

    /**
     * @brief Concept to check if NS::to_string(T) exists for a given type.
     */
    template<typename T>
    concept HasNsToString = requires(T t)
    {
        { NS::to_string(t) } -> std::convertible_to<std::string>;
    };

    /**
     * @brief Formatter for Foundation (NS) types that support NS::to_string.
     */
    template <HasNsToString T>
    struct formatter<T> : formatter<std::string_view>
    {
        auto format(const T& value, format_context& ctx) const -> decltype(ctx.out())
        {
            return fmt::format_to(ctx.out(), "{}", NS::to_string(value));
        }
    };
}

#endif
