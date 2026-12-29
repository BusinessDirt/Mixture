-- Export the engine's resolved Release settings without rebuilding its PCH.
newaction {
    trigger = "compdb",
    description = "Export Release compile commands for Mixture",
    onProject = function(prj)
        if prj.name ~= "Mixture" then return end

        if IncludeDir.vulkan == "" then
            error("Set VULKAN_SDK before exporting compile commands for Mixture")
        end

        local cfg = premake.project.getconfig(prj, "Release")
        local windows = cfg.system == "windows"
        local args = windows and { "clang-cl", "/std:c++latest", "/O2" }
            or { "clang++", "-std=" .. cfg.cppdialect:lower(), "-O2" }
        if cfg.system == "macosx" then
            table.insert(args, "-arch")
            table.insert(args, cfg.architecture == "AARCH64" and "arm64" or "x86_64")
            table.insert(args, "-isysroot")
            local sdk = os.outputof("xcrun --sdk macosx --show-sdk-path")
            table.insert(args, (sdk:gsub("%s+$", "")))
            -- Metal guards precede the first include and depend on the Xcode PCH.
            table.insert(args, "-include")
            table.insert(args, "mxpch.hpp")
        elseif windows then
            table.insert(args, "/FImxpch.hpp")
        end
        for _, define in ipairs(cfg.defines) do
            table.insert(args, "-D" .. define)
        end
        for _, dir in ipairs(cfg.includedirs) do
            table.insert(args, "-I" .. dir)
        end
        for _, dir in ipairs(cfg.externalincludedirs) do
            table.insert(args, (windows and "/external:I" or "-isystem") .. dir)
        end
        local entries = {}
        for _, file in ipairs(cfg.files) do
            local ext = path.getextension(file)
            if ext == ".cpp" or ext == ".mm" then
                table.insert(entries, {
                    directory = prj.location,
                    file = file,
                    arguments = table.join(args, cfg.buildoptions, { "-c", file })
                })
            end
        end
        local dir = path.join(rootdir, "build")
        os.mkdir(dir)
        local output = assert(io.open(path.join(dir, "compile_commands.json"), "w"))
        assert(output:write(json.encode(entries)))
        assert(output:close())
    end
}
