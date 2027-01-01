project "Mixture"
    kind "StaticLib"
    common_language_spec()
    staticruntime "off"

    pchsource "src/mxpch.cpp"

    files { "include/**.hpp", "src/**.cpp", "include/**.h", "src/**.mm" }

    defines {
        'MIXTURE_VERSION="' .. engine_version .. '"',
        "MIXTURE_VERSION_MAJOR=" .. version_major,
        "MIXTURE_VERSION_MINOR=" .. version_minor,
        "MIXTURE_VERSION_PATCH=" .. version_patch
    }

    includedirs {
        "include"
    }

    externalincludedirs {
        "../vendor/cgltf",
        "../vendor/miniaudio",
        "../vendor/lua",
        "../Opal/include",

        "%{IncludeDir.spdlog}",
        "%{IncludeDir.imgui}",
        "%{IncludeDir.vulkan}",
        "%{IncludeDir.glfw}",
        "%{IncludeDir.glm}",
        "%{IncludeDir.spirv_reflect}",
        "%{IncludeDir.stb_image}",
        "%{IncludeDir.flecs}"
    }

    targetdir ("%{wks.location}/bin/" .. outputdir .. "/%{prj.name}")
    objdir ("%{wks.location}/bin-int/" .. outputdir .. "/%{prj.name}")

    filter "system:not windows"
        removefiles { "src/Platform/D3D12/**" }

    filter "system:not macosx"
        removefiles { "src/Platform/Metal/**" }

    filter "system:linux"
        buildoptions { "-fms-extensions" }

    filter "system:macosx"
        buildoptions { "-fms-extensions" }
        externalincludedirs { "%{IncludeDir.metal}" }
        links {
            "Metal.framework",
            "QuartzCore.framework",
            "Foundation.framework",
            "Cocoa.framework",
            "AppKit.framework"
        }

    filter "configurations:Debug"
        defines { "OPAL_DEBUG" }
        runtime "Debug"
        symbols "On"

    filter "configurations:Release"
        defines { "OPAL_RELEASE" }
        runtime "Release"
        optimize "On"
        symbols "On"

    filter "configurations:Dist"
        defines { "OPAL_DIST" }
        runtime "Release"
        optimize "On"
        symbols "Off"

    filter "action:xcode4"
        pchheader "include/mxpch.hpp"
        filter "files:**.mm"
            compileas "Objective-C++"  -- Compile .mm files as Objective-C++

    -- Add the /utf-8 flag
    filter "system:windows" -- Only apply for MSVC toolset
        buildoptions { "/utf-8" }
        pchheader "mxpch.hpp"
