"""Enforce the engine's module layering through #include directives.

Each Engine/<Module> may include only the modules listed for it below (and itself). Layers, bottom to top:

    Core
    Platform, RHI, Audio, Physics, Shaders
    Renderer, Network
    UI
    Scripting
    Runtime
    Editor, Player, Tools, Templates, Tests

ImGui is a debug/editor dependency: only Runtime and the applications above it may include it.

Usage:
    python Scripts/check_layers.py
"""

import re
import subprocess
import sys

ENGINE_ALLOWED = {
    "Core": set(),
    "Platform": {"Core"},
    "RHI": {"Core"},
    "Audio": {"Core"},
    "Physics": {"Core"},
    "Shaders": {"Core"},
    "Renderer": {"Core", "RHI", "Physics", "Shaders"},
    "Network": {"Core", "Physics"},
    "UI": {"Core", "RHI", "Renderer"},
    "Scripting": {"Core", "Platform", "Physics", "Audio"},
    "Runtime": {"Core", "Platform", "RHI", "Audio", "Physics", "Shaders", "Renderer", "Network", "UI", "Scripting"},
}
ALL_ENGINE = set(ENGINE_ALLOWED)
# Top-level directories outside Engine/: everything in the engine, and Editor only for Editor and Tests.
APP_ALLOWED = {
    "Editor": ALL_ENGINE | {"Editor"},
    "Player": ALL_ENGINE,
    "Tools": ALL_ENGINE,
    "Templates": ALL_ENGINE,
    "Tests": ALL_ENGINE | {"Editor"},
}
IMGUI_ALLOWED = {"Runtime", "Editor", "Player", "Tools", "Templates", "Tests"}

INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
SOURCE = re.compile(r"\.(h|hpp|cpp|inl|hlsl|hlsli)$")


def module_of(path):
    parts = path.split("/")
    if parts[0] == "Engine" and len(parts) > 2:
        return parts[1]
    return parts[0]


def included_module(target):
    parts = target.split("/")
    if parts[0] == "Engine" and len(parts) > 2:
        return parts[1]
    if parts[0] == "Editor" and len(parts) > 1:
        return "Editor"
    return None


def main():
    files = subprocess.run(["git", "ls-files", "Engine", *APP_ALLOWED], capture_output=True, text=True,
                           check=True).stdout.splitlines()
    problems = []
    for path in files:
        if not SOURCE.search(path):
            continue
        source = module_of(path)
        allowed = ENGINE_ALLOWED.get(source, APP_ALLOWED.get(source))
        if allowed is None:
            continue
        with open(path, encoding="utf-8", errors="replace") as handle:
            for number, line in enumerate(handle, 1):
                match = INCLUDE.match(line)
                if not match:
                    continue
                target = match.group(1)
                if target.lower().startswith("imgui") and source not in IMGUI_ALLOWED:
                    problems.append(f"{path}:{number}: {source} may not include ImGui ({target})")
                    continue
                dest = included_module(target)
                if dest and dest != source and dest not in allowed:
                    problems.append(f"{path}:{number}: {source} may not include {dest} ({target})")
    for problem in problems:
        print(problem)
    print(f"[layers] {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
