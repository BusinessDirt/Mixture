-- vendor/premake/dependencies/imgui.lua

IncludeDir["imgui"] = "%{wks.location}/vendor/imgui"

project "ImGui"
    kind "StaticLib"
    language "C++"
    cppdialect "C++17"
    staticruntime "off"

    targetdir ("%{wks.location}/bin/" .. outputdir .. "/%{prj.name}")
    objdir ("%{wks.location}/bin-int/" .. outputdir .. "/%{prj.name}")

    files {
        "%{wks.location}/vendor/imgui/imconfig.h",
        "%{wks.location}/vendor/imgui/imgui.h",
        "%{wks.location}/vendor/imgui/imgui.cpp",
        "%{wks.location}/vendor/imgui/imgui_draw.cpp",
        "%{wks.location}/vendor/imgui/imgui_internal.h",
        "%{wks.location}/vendor/imgui/imgui_tables.cpp",
        "%{wks.location}/vendor/imgui/imgui_widgets.cpp",
        "%{wks.location}/vendor/imgui/imstb_rectpack.h",
        "%{wks.location}/vendor/imgui/imstb_textedit.h",
        "%{wks.location}/vendor/imgui/imstb_truetype.h",
        "%{wks.location}/vendor/imgui/imgui_demo.cpp",
        "%{wks.location}/vendor/imgui/backends/imgui_impl_glfw.h",
        "%{wks.location}/vendor/imgui/backends/imgui_impl_glfw.cpp",
        "%{wks.location}/vendor/imgui/backends/imgui_impl_vulkan.h",
        "%{wks.location}/vendor/imgui/backends/imgui_impl_vulkan.cpp"
    }

    externalincludedirs {
        "%{IncludeDir.imgui}",
        "%{IncludeDir.glfw}",
        "%{IncludeDir.vulkan}"
    }

    filter "system:linux"
  	    pic "On"

    filter "system:macosx"
        files {
            "%{wks.location}/vendor/imgui/backends/imgui_impl_metal.h",
            "%{wks.location}/vendor/imgui/backends/imgui_impl_metal.mm"
        }
        links {
            "Metal.framework",
            "QuartzCore.framework",
            "Foundation.framework",
            "Cocoa.framework",
            "AppKit.framework"
        }

    filter "action:xcode4"
        filter "files:**.mm"
            compileas "Objective-C++"

    filter { "toolset:msc*" }
        files { "%{wks.location}/vendor/imgui/misc/debuggers/*.natvis" }

    filter "configurations:Debug"
        runtime "Debug"
  	    symbols "on"

    filter "configurations:Release"
  	    runtime "Release"
  	    optimize "on"

    filter "configurations:Dist"
  	    runtime "Release"
  	    optimize "on"
        symbols "off"
