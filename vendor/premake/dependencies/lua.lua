project "Lua"
    kind "StaticLib"
    language "C"
    staticruntime "off"
    targetdir ("%{wks.location}/bin/" .. outputdir .. "/%{prj.name}")
    objdir ("%{wks.location}/bin-int/" .. outputdir .. "/%{prj.name}")
    files { "%{wks.location}/vendor/lua/*.c", "%{wks.location}/vendor/lua/*.h" }
    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"
    filter "configurations:Release or Dist"
        runtime "Release"
        optimize "on"
    filter {}
