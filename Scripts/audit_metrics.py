"""Code-health metrics for the refactor (Docs/refactor/PROGRESS.md records them per step).

Usage: python Scripts/audit_metrics.py [--format]
  --format  also count files that clang-format would change (slower).

Function lengths come from a brace-matching heuristic tuned for this codebase's Allman style;
treat them as close estimates. clang-tidy readability-function-size is the authority once enabled.
"""

import collections
import pathlib
import re
import subprocess
import sys

FIRST_PARTY = ["Engine", "Editor", "Tools", "Player", "Templates"]
CODE_RE = re.compile(r"\.(h|hpp|cpp|inl)$")
UPPER_LAYERS = "Runtime|Renderer|RHI|Physics|Audio|Network|Platform|UI"
CONTROL_RE = re.compile(
    r"^\s*(if|for|while|switch|else|do|catch|try|namespace|struct|class|enum|union)\b|=\s*$|^\s*\[")


def tracked(*paths: str) -> list[str]:
    out = subprocess.run(["git", "ls-files", *paths], capture_output=True, text=True, check=True).stdout
    return [f for f in out.splitlines() if CODE_RE.search(f)]


def read(path: str) -> str:
    return pathlib.Path(path).read_text(encoding="utf-8", errors="ignore")


def function_lengths(files: dict[str, str]) -> list[tuple[int, str, str]]:
    found = []
    for path, text in files.items():
        if not path.endswith((".cpp", ".inl", ".h")):
            continue
        lines = text.split("\n")
        for i, line in enumerate(lines):
            brace = re.match(r"^(\s*)\{\s*$", line)
            if not brace or i == 0:
                continue
            start = i - 1
            while start > 0 and not re.search(r"\w+\s*\(", lines[start]) and start > i - 6:
                start -= 1
            signature = " ".join(part.strip() for part in lines[start:i])
            if "(" not in signature or ")" not in signature or signature.endswith(";"):
                continue
            if CONTROL_RE.search(lines[start]) or re.search(r"=\s*\[", signature):
                continue
            if re.match(r"^\s*(#|//)", lines[start]):
                continue
            indent = brace.group(1)
            for j in range(i + 1, len(lines)):
                if lines[j].rstrip() in (indent + "}", indent + "};"):
                    name = re.search(r"([~\w:]+)\s*\(", signature)
                    found.append((j - i + 1, f"{path}:{start + 1}", name.group(1) if name else signature[:40]))
                    break
    return sorted(found, reverse=True)


def main() -> int:
    paths = tracked(*FIRST_PARTY)
    files = {p: read(p) for p in paths}
    headers = {p: t for p, t in files.items() if p.endswith((".h", ".hpp"))}

    def count(pattern: str) -> int:
        return sum(len(re.findall(pattern, t, re.M)) for t in files.values())

    funcs = function_lengths(files)
    renderer_h = read("Engine/Renderer/SceneRenderer.h")

    naming = collections.Counter()
    decl_re = re.compile(
        r"^\s+(?:virtual\s+|static\s+|inline\s+|\[\[nodiscard\]\]\s+|constexpr\s+|explicit\s+)*"
        r"[\w:<>\*&,\s]+?\s+([A-Za-z_]\w*)\s*\([^;{]*\)\s*(?:const)?\s*(?:noexcept)?\s*(?:override|final)?"
        r"\s*(?:=\s*0|=\s*default|=\s*delete)?\s*[;{]", re.M)
    for text in headers.values():
        for m in decl_re.finditer(text):
            name = m.group(1)
            if name.startswith("operator") or name in ("if", "for", "while", "return", "switch", "sizeof"):
                continue
            naming["PascalCase" if name[0].isupper() else "camelCase"] += 1

    upward = [(p, m.group(1)) for p, t in files.items() if p.startswith("Engine/Core/")
              for m in re.finditer(rf'#include\s+"Engine/({UPPER_LAYERS})/', t)]
    imgui_runtime = [p for p, t in files.items() if p.startswith("Engine/Runtime/") and re.search(r"#include\s+[<\"]imgui", t)]
    namespaces = collections.Counter(m.group(1).split("::")[0] for t in files.values()
                                     for m in re.finditer(r"^namespace\s+([\w:]+)", t, re.M))
    singletons = collections.Counter(m.group(1) for p, t in files.items() if not p.startswith("Templates/")
                                     for m in re.finditer(r"(\w+)::[Gg]et\(\)", t))
    long_lines = sum(1 for t in files.values() for line in t.split("\n") if len(line.expandtabs(4)) > 120)
    engine_ctx = read("Engine/Core/EngineContext.h")

    print(f"first-party code files      {len(paths)}")
    print(f"functions > 120 lines       {sum(1 for f in funcs if f[0] > 120)}")
    print(f"functions > 60 lines        {sum(1 for f in funcs if f[0] > 60)}")
    print(f"longest functions           " + "; ".join(f"{n} {name}" for n, _, name in funcs[:5]))
    print(f"SceneRenderer m_ fields     {sum(1 for m in re.findall(r'^\s+[\w:<>,\s\*&\[\]]+\s+m_\w+', renderer_h, re.M) if not m.split()[0] == 'return')}")
    print(f"header function names       {dict(naming)}")
    print(f"top-level namespaces        {dict(namespaces.most_common())}")
    print(f"try / throw / catch(...)    {count(r'\btry\s*\{')} / {count(r'\bthrow\b[^;]*;')} / {count(r'catch\s*\(\s*\.\.\.\s*\)')}")
    print(f"Core upward includes        {len(upward)} in {len({p for p, _ in upward})} files {dict(collections.Counter(l for _, l in upward))}")
    print(f"ImGui in Engine/Runtime     {len(imgui_runtime)} files")
    print(f"EngineContext users         {sum(1 for t in files.values() if 'EngineContext' in t)}")
    print(f"void* in EngineContext.h    {len(re.findall(r'void\*', engine_ctx))}")
    print(f"::Get() singletons          {dict(singletons.most_common(8))}")
    print(f"reinterpret/const_cast      {count(r'reinterpret_cast')} / {count(r'const_cast')}")
    print(f"shared_ptr<Scene>           {count(r'shared_ptr<\s*(?:[\w:]*::)?Scene\s*>')}")
    print(f"lines > 120 columns         {long_lines}")
    print(f"test source files           {len(tracked('Tests'))}")

    if "--format" in sys.argv:
        dirty = 0
        for path in paths:
            result = subprocess.run(["clang-format", "--dry-run", path], capture_output=True,
                                    text=True, encoding="utf-8", errors="replace")
            dirty += 1 if "warning" in (result.stderr or "") else 0
        print(f"files clang-format changes  {dirty} / {len(paths)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
