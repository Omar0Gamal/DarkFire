"""Keep functions short: clang-tidy's readability-function-size with a 120-line limit (Docs/conventions.md).

Functions that were already longer when the check was introduced are listed per file in
Scripts/function_size_baseline.txt. A file may not gain oversized functions, and its baseline count must drop as
functions are split (the check fails until the baseline is lowered to match), so the list only shrinks.

Usage:
    python Scripts/check_function_size.py                   # every source file (about 10 minutes)
    python Scripts/check_function_size.py --changed <rev>   # sources affected by changes since <rev> (CI)
    python Scripts/check_function_size.py --write-baseline  # full run, rewrite the baseline
    python Scripts/check_function_size.py --list            # also print every oversized function

Needs compile_commands.json (python Scripts/gen_compile_commands.py) and clang-tidy 21.x on PATH.
"""

import argparse
import collections
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_naming import ROOT, all_sources, changed_sources  # noqa: E402

BASELINE = ROOT / "Scripts" / "function_size_baseline.txt"
CHECK = "readability-function-size"
WARNING = re.compile(r"^(.*?):(\d+):(\d+): warning: function '([^']*)' exceeds recommended size/complexity "
                     r"thresholds \[" + CHECK + r"\]$", re.M)


def run_tidy(source):
    result = subprocess.run(["clang-tidy", "-p", str(ROOT), "--quiet", f"--checks=-*,{CHECK}", source],
        capture_output=True, text=True, encoding="utf-8", errors="replace")
    return WARNING.findall(result.stdout)


def read_baseline():
    counts = {}
    if BASELINE.exists():
        for line in BASELINE.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line and not line.startswith("#"):
                count, path = line.split(maxsplit=1)
                counts[path] = int(count)
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--changed", metavar="REV", help="only check sources affected by changes since REV")
    parser.add_argument("--write-baseline", action="store_true", help="rewrite the baseline from a full run")
    parser.add_argument("--list", action="store_true", help="print every oversized function found")
    args = parser.parse_args()

    sources = all_sources()
    if args.changed and not args.write_baseline:
        sources = changed_sources(sources, args.changed)
    print(f"[function-size] checking {len(sources)} source files")

    # A header is analysed with every source that includes it; count each function once.
    found = set()
    with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        for warnings in pool.map(run_tidy, sources):
            for path, line, _column, name in warnings:
                if "ThirdParty" not in path:
                    found.add((os.path.relpath(path, ROOT).replace("\\", "/"), int(line), name))
    per_file = collections.Counter(path for path, _line, _name in found)
    if args.list:
        for path, line, name in sorted(found):
            print(f"{path}:{line}: {name}")

    if args.write_baseline:
        lines = ["# Oversized functions per file, from Scripts/check_function_size.py --write-baseline.",
                 "# Only ever lower these counts."]
        lines += [f"{count} {path}" for path, count in sorted(per_file.items())]
        BASELINE.write_text("\n".join(lines) + "\n", encoding="utf-8")
        print(f"[function-size] baseline: {sum(per_file.values())} functions in {len(per_file)} files")
        return 0

    baseline = read_baseline()
    checked = {os.path.relpath(source, ROOT).replace("\\", "/") for source in sources}
    problems = []
    for path, count in sorted(per_file.items()):
        allowed = baseline.get(path, 0)
        if count > allowed:
            names = ", ".join(sorted(f"{name} (line {line})" for p, line, name in found if p == path))
            problems.append(f"{path}: {count} functions over 120 lines, baseline allows {allowed}: {names}")
    for path, allowed in sorted(baseline.items()):
        if (path in checked or not args.changed) and per_file.get(path, 0) < allowed:
            problems.append(f"{path}: baseline allows {allowed} but only {per_file.get(path, 0)} remain; "
                            f"lower it in {BASELINE.name}")
    for problem in problems:
        print(problem)
    print(f"[function-size] {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
