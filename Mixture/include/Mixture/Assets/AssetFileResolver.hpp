#pragma once

#include "Mixture/Assets/IAsset.hpp"
#include "Mixture/Core/Base.hpp"

#include <filesystem>
#include <optional>

namespace Mixture
{
    /** Resolves typed logical asset paths to paths readable by AssetManager. */
    class IAssetFileResolver
    {
    public:
        virtual ~IAssetFileResolver() = default;

        virtual std::optional<std::filesystem::path> Resolve(
            AssetType type, const std::filesystem::path& path) const = 0;

        /** Prefer the working tree when present, with a macOS app bundle fallback. */
        static std::filesystem::path DefaultRoot();

        /** Always resolve against the explicitly supplied root. */
        static Ref<IAssetFileResolver> Create(const std::filesystem::path& root);
    };
}
