"""Check identifier naming (Docs/conventions.md) with clang-tidy's readability-identifier-naming.

Usage:
    python Scripts/check_naming.py                   # every source file (about 10 minutes)
    python Scripts/check_naming.py --changed <rev>   # sources changed since <rev>, plus sources including
                                                     # changed headers (what CI runs)

Needs compile_commands.json (python Scripts/gen_compile_commands.py) and clang-tidy 21.x on PATH.
"""

import argparse
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WARNING = re.compile(r"^(.*?):(\d+):(\d+): warning: (.*) \[readability-identifier-naming\]$", re.M)


def all_sources():
    database = ROOT / "compile_commands.json"
    if not database.exists():
        sys.exit("[naming] compile_commands.json missing; run python Scripts/gen_compile_commands.py")
    entries = json.loads(database.read_text(encoding="utf-8"))
    # A stale database can name files deleted since it was generated; skip those.
    return sorted({entry["file"] for entry in entries if Path(entry["file"]).exists()})


def changed_sources(sources, base):
    diff = subprocess.run(["git", "diff", "--name-only", base, "HEAD"], capture_output=True, text=True, cwd=ROOT,
        check=True).stdout.split()
    changed = {str((ROOT / path).resolve()).lower() for path in diff}
    headers = {Path(path).name for path in diff if re.search(r"\.(h|hpp|inl)$", path)}
    selected = []
    for source in sources:
        if source.lower() in changed:
            selected.append(source)
            continue
        if headers:
            text = Path(source).read_text(encoding="utf-8", errors="replace")
            if any(re.search(rf'#include\s+["<][^">]*\b{re.escape(name)}[">]', text) for name in headers):
                selected.append(source)
    return selected


def run_tidy(source):
    result = subprocess.run(["clang-tidy", "-p", str(ROOT), "--quiet", source], capture_output=True, text=True,
        encoding="utf-8", errors="replace")
    return WARNING.findall(result.stdout)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--changed", metavar="REV", help="only check sources affected by changes since REV")
    args = parser.parse_args()

    sources = all_sources()
    if args.changed:
        sources = changed_sources(sources, args.changed)
    print(f"[naming] checking {len(sources)} source files")

    findings = set()
    with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        for warnings in pool.map(run_tidy, sources):
            for path, line, column, message in warnings:
                if "ThirdParty" not in path:
                    findings.add((os.path.relpath(path, ROOT), int(line), int(column), message))

    for path, line, column, message in sorted(findings):
        print(f"{path}:{line}:{column}: {message}")
    print(f"[naming] {len(findings)} naming violations")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
