-- Aggregate the resolved first-party Release configurations once per action.
local targets = { Mixture = true, Opal = true, Tests = true, Editor = true }
local entries = {}
newaction {
    trigger = "compdb",
    description = "Export Release compile commands for first-party targets",
    onProject = function(prj)
        if not targets[prj.name] then return end

        if IncludeDir.vulkan == "" then
            error("Set VULKAN_SDK before exporting compile commands for first-party targets")
        end

        local cfg = premake.project.getconfig(prj, "Release")
        local windows = cfg.system == "windows"
        local dialect = cfg.cppdialect:lower()
        -- clang-cl may ignore /std:c++23. Forward the exact standard to Clang.
        local windowsStandard = dialect == "c++23" and "/clang:-std=c++23" or "/std:" .. dialect
        local args = windows and { "clang-cl", windowsStandard, "/O2" }
            or { "clang++", "-std=" .. dialect, "-O2" }
        if cfg.system == "macosx" then
            local arch = cfg.architecture:lower()
            table.insert(args, "-arch")
            table.insert(args, (arch == "aarch64" or arch == "arm64") and "arm64" or "x86_64")
            table.insert(args, "-isysroot")
            local sdk = os.outputof("xcrun --sdk macosx --show-sdk-path")
            table.insert(args, (sdk:gsub("%s+$", "")))
            -- Metal guards precede the first include and depend on the Xcode PCH.
            if prj.name == "Mixture" then
                table.insert(args, "-include")
                table.insert(args, "mxpch.hpp")
            end
        elseif windows and prj.name == "Mixture" then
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
    end,
    onEnd = function()
        local dir = path.join(rootdir, "build")
        os.mkdir(dir)
        local output = assert(io.open(path.join(dir, "compile_commands.json"), "w"))
        assert(output:write(json.encode(entries)))
        assert(output:close())
    end
}
