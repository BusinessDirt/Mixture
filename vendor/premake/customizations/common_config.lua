-- Sets Language and version
function common_language_spec()
    language "C++"
    -- VS 2022 lacks the final stdcpp23 MSBuild setting.
    if _ACTION == "vs2022" then
        cppdialect "C++latest"
    else
        cppdialect "C++23"
    end
end

function common_target()
    targetdir ("%{wks.location}/bin/" .. outputdir .. "/%{prj.name}")
    objdir ("%{wks.location}/bin-int/" .. outputdir .. "/%{prj.name}")
    debugdir "%{wks.location}"
end

-- files, includedirs (./include), libdirs (vulkan)
function common_directories()
    files { "include/**.hpp", "src/**.cpp" }
    includedirs { "include" }
    libdirs { "%{LibraryDir.vulkan}" }
end

function application_externalincludedirs()
    return {
        "%{IncludeDir.spdlog}",
        "%{IncludeDir.imgui}",
        "%{IncludeDir.vulkan}",
        "%{IncludeDir.glm}",
        "%{IncludeDir.spirv_reflect}",
        "%{IncludeDir.stb_image}",
        "%{IncludeDir.flecs}"
    }
end

function application_links()
    return {
        "Mixture",
        "Flecs",
        "ImGui",
        "SPIRV-Reflect",
        "GLFW",
        "Opal"
    }
end

function application_debug_links()
    return {
        "%{Library.slang_debug}",
        "%{Library.spirv_cross_debug}",
        "%{Library.spirv_cross_glsl_debug}",
        "%{Library.spirv_cross_msl_debug}"
    }
end

function application_ndebug_links()
    return {
        "%{Library.slang_release}",
        "%{Library.spirv_cross_release}",
        "%{Library.spirv_cross_glsl_release}",
        "%{Library.spirv_cross_msl_release}"
    }
end

function application_debug_settings()
    defines { "OPAL_DEBUG" }
    runtime "Debug"
    symbols "On"
    links { application_debug_links() }
end

function application_release_settings()
    defines { "OPAL_RELEASE" }
    runtime "Release"
    optimize "On"
    symbols "On"
    links { application_ndebug_links() }
end

function application_dist_settings()
    defines { "OPAL_DIST" }
    runtime "Release"
    optimize "On"
    symbols "Off"
    links { application_ndebug_links() }
end

function windows_settings()
    links { "%{Library.vulkan}", "Psapi", "d3d12", "dxgi", "dxguid" }
    buildoptions { "/utf-8" }
end

function linux_settings()
    links { "%{Library.vulkan}", "X11" }
end

function xcode_settings()
    -- Premake emits includedirs as quote-only paths on Xcode. Track engine
    -- headers as ordinary dependencies for both quoted and angled includes.
    buildoptions { "-I../Mixture/include", "-I../Opal/include" }
    local vulkanSDK = os.getenv("VULKAN_SDK") or ""
    local vulkanFW = vulkanSDK .. "/Frameworks"
    local vulkanLibs = vulkanSDK .. "/Lib"

    links {
        "vulkan.framework",
        "Metal.framework",
        "Cocoa.framework",
        "Foundation.framework",
        "IOKit.framework",
        "QuartzCore.framework",
        "AppKit.framework"
    }

    frameworkdirs {
        vulkanFW,
        "/System/Library/Frameworks",
        "%{LibraryDir.vulkan}"
    }

    xcodebuildsettings {
        ["LD_RUNPATH_SEARCH_PATHS"] = "@executable_path/../Frameworks @loader_path/../Frameworks " .. vulkanFW .. " " .. vulkanLibs,
    }

    buildoutputs { "%{cfg.targetdir}/Assets" }
    postbuildcommands {
        "rm -rf \"%{cfg.targetdir}/Assets\"",
        "ln -sf \"" .. rootdir .. "/Assets\" \"%{cfg.targetdir}/Assets\""
    }

end

function script_host()
    prebuildcommands {
        'dotnet build "%{wks.location}/Managed/ScriptHost.csproj" -c Release -o "%{cfg.targetdir}/Managed" --nologo'
    }
end
