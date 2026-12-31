import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
PREMAKE = ROOT / "vendor/premake/bin" / ("premake5.exe" if os.name == "nt" else "premake5")


@unittest.skipUnless(PREMAKE.is_file(), "requires Premake from Setup.py")
class CompileCommandsTests(unittest.TestCase):
    def export(self, system, architecture, dialect):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            exporter = (ROOT / "Scripts/CompileCommands.lua").as_posix()
            # Exercise the exporter with resolved values, independent of host
            # architecture aliases and the availability of a macOS SDK.
            (root / "premake5.lua").write_text(f"""
rootdir = path.getabsolute(".")
IncludeDir = {{ vulkan = "sdk" }}
workspace "Fixture"
    configurations {{ "Release" }}
project "Mixture"
    kind "StaticLib"
    language "C++"
    files {{ "sample.cpp" }}
    cppdialect "{dialect}"
local getconfig = premake.project.getconfig
premake.project.getconfig = function(prj, name, ...)
    local cfg = getconfig(prj, name, ...)
    if name == "Release" then
        cfg.system = "{system}"
        cfg.architecture = "{architecture}"
    end
    return cfg
end
os.outputof = function() return "/fixture/sdk" end
dofile([=[{exporter}]=])
""", encoding="utf-8")
            (root / "sample.cpp").touch()
            subprocess.run([PREMAKE, "compdb"], cwd=root, check=True)
            database = root / "build/compile_commands.json"
            return json.loads(database.read_text(encoding="utf-8"))[0]["arguments"]

    def test_macos_architecture_aliases(self):
        for architecture, expected in (("AARCH64", "arm64"), ("ARM64", "arm64"), ("x86_64", "x86_64")):
            with self.subTest(architecture=architecture):
                args = self.export("macosx", architecture, "C++23")
                self.assertEqual(args[args.index("-arch") + 1], expected)
                self.assertIn("-std=c++23", args)

    def test_windows_uses_release_dialect(self):
        for dialect, flag in (("C++20", "/std:c++20"), ("C++23", "/clang:-std=c++23"),
                              ("C++latest", "/std:c++latest")):
            with self.subTest(dialect=dialect):
                args = self.export("windows", "x86_64", dialect)
                self.assertEqual(args[0], "clang-cl")
                self.assertEqual([arg for arg in args if arg.startswith(("/std:", "/clang:-std="))], [flag])

    def test_workspace_preserves_target_flags_and_excludes_dependencies(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            exporter = (ROOT / "Scripts/CompileCommands.lua").as_posix()
            projects = ["Opal", "Mixture", "Tests", "Editor", "ThirdParty"]
            script = ['rootdir = path.getabsolute(".")', 'IncludeDir = { vulkan = "sdk" }',
                      'workspace "Fixture"', 'architecture "x86_64"', 'configurations { "Release" }']
            for project in projects:
                (root / f"{project}.cpp").touch()
                script.extend([f'project "{project}"', 'kind "StaticLib"', 'language "C++"',
                               'cppdialect "C++23"', f'files {{ "{project}.cpp" }}',
                               f'defines {{ "TARGET_{project}" }}'])
            script.append(f'dofile([=[{exporter}]=])')
            (root / "premake5.lua").write_text("\n".join(script), encoding="utf-8")
            subprocess.run([PREMAKE, "compdb"], cwd=root, check=True)
            entries = json.loads((root / "build/compile_commands.json").read_text(encoding="utf-8"))
            self.assertCountEqual([Path(row["file"]).stem for row in entries], projects[:-1])
            for row in entries:
                target = Path(row["file"]).stem
                self.assertIn(f"-DTARGET_{target}", row["arguments"])
                if target != "Mixture":
                    self.assertNotIn("mxpch.hpp", " ".join(row["arguments"]))
