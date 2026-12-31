#pragma once

#include "Mixture/Core/Base.hpp"
#include <string_view>

namespace Mixture::RuntimeFixtures
{
    inline constexpr std::string_view Triangle =
        "Mesh 1 3 3\n"
        "-1 -1 0 0 0 1 0 0\n"
        "1 -1 0 0 0 1 1 0\n"
        "0 1 0 0 0 1 0.5 1\n"
        "0 1 2";
    inline constexpr std::string_view Surface = "Material 1 Shader 101 Texture 102 Roughness float 0.375";

    inline Vector<char> FixtureBytes(std::string_view text)
    {
        return Vector<char>(text.begin(), text.end());
    }
}
