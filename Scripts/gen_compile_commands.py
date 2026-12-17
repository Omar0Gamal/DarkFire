"""Generate compile_commands.json from the premake-generated .vcxproj files.

Premake has no built-in compile-database export. clang-tidy and clangd need one, so this reads each first-party
project's include directories, defines and source list for one configuration and writes compile_commands.json at
the repository root (gitignored).

Usage:
    python Scripts/gen_compile_commands.py [--config Release]
"""

import argparse
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NS = {"m": "http://schemas.microsoft.com/developer/msbuild/2003"}
PROJECTS = [
    "Engine/DarkFire.vcxproj",
    "Player/Player.vcxproj",
    "Editor/Editor.vcxproj",
    "Tests/Tests.vcxproj",
    "Tools/dfcook/dfcook.vcxproj",
    "Tools/dfnew/dfnew.vcxproj",
    "Templates/Empty3D/Empty3D.vcxproj",
    "Templates/GraphicsTest3D/GraphicsTest3D.vcxproj",
    "Templates/Playground3D/Playground3D.vcxproj",
]


def split_list(value):
    return [item for item in (value or "").split(";") if item and not item.startswith("%(")]


def project_flags(project, config):
    condition = f"'$(Configuration)|$(Platform)'=='{config}|x64'"
    for group in project.findall("m:ItemDefinitionGroup", NS):
        if group.get("Condition") != condition:
            continue
        compile_node = group.find("m:ClCompile", NS)
        if compile_node is None:
            continue
        includes = split_list(compile_node.findtext("m:AdditionalIncludeDirectories", "", NS))
        defines = split_list(compile_node.findtext("m:PreprocessorDefinitions", "", NS))
        return includes, defines
    return None, None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--config", default="Release")
    args = parser.parse_args()

    entries = []
    for relative in PROJECTS:
        path = ROOT / relative
        if not path.exists():
            print(f"[compile_commands] missing {relative}; run Scripts\\Setup.bat first")
            return 1
        project = ET.parse(path).getroot()
        includes, defines = project_flags(project, args.config)
        if includes is None:
            print(f"[compile_commands] no {args.config} configuration in {relative}")
            return 1

        project_dir = path.parent
        flags = ["clang-cl", "/std:c++20", "/EHsc", "/utf-8", "/Zc:preprocessor", "/Zc:__cplusplus", "/permissive-"]
        flags += [f"/I{(project_dir / include).resolve()}" for include in includes]
        flags += [f"/D{define}" for define in defines or []]

        for item in project.iter(f"{{{NS['m']}}}ClCompile"):
            source = item.get("Include")
            if not source or not re.search(r"\.(c|cpp)$", source):
                continue
            file_path = (project_dir / source).resolve()
            if "ThirdParty" in file_path.parts:
                continue
            entries.append({
                "directory": str(project_dir),
                "file": str(file_path),
                "arguments": flags + ["/c", str(file_path)],
            })

    output = ROOT / "compile_commands.json"
    output.write_text(json.dumps(entries, indent=1), encoding="utf-8")
    print(f"[compile_commands] wrote {len(entries)} entries ({args.config}) to {output.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
