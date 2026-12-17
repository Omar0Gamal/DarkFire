"""Check (or apply) clang-format on first-party C++ sources.

Usage:
    python Scripts/check_format.py          # report files that need formatting, exit 1 if any
    python Scripts/check_format.py --fix    # format them in place

CI pins clang-format 21.1.8 (pip install clang-format==21.1.8); other versions can format differently.
"""

import argparse
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

SOURCE_DIRS = ["Engine", "Editor", "Player", "Tests", "Tools", "Templates"]
SOURCE_PATTERN = re.compile(r"\.(h|hpp|cpp|inl)$")
EXPECTED_MAJOR = "21"


def list_sources():
    result = subprocess.run(["git", "ls-files", *SOURCE_DIRS], capture_output=True, text=True, check=True)
    return [path for path in result.stdout.splitlines() if SOURCE_PATTERN.search(path)]


def needs_format(path):
    result = subprocess.run(["clang-format", "--dry-run", "--Werror", path], capture_output=True, text=True)
    return result.returncode != 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--fix", action="store_true", help="format files in place")
    args = parser.parse_args()

    version = subprocess.run(["clang-format", "--version"], capture_output=True, text=True).stdout.strip()
    match = re.search(r"version (\d+)\.", version)
    if not match or match.group(1) != EXPECTED_MAJOR:
        print(f"[format] warning: expected clang-format {EXPECTED_MAJOR}.x, found: {version or 'none'}")

    files = list_sources()
    if args.fix:
        with ThreadPoolExecutor() as pool:
            list(pool.map(lambda path: subprocess.run(["clang-format", "-i", path], check=True), files))
        print(f"[format] formatted {len(files)} files")
        return 0

    with ThreadPoolExecutor() as pool:
        flags = list(pool.map(needs_format, files))
    unformatted = [path for path, flag in zip(files, flags) if flag]
    for path in unformatted:
        print(f"[format] needs formatting: {path}")
    print(f"[format] {len(files) - len(unformatted)}/{len(files)} files formatted")
    return 1 if unformatted else 0


if __name__ == "__main__":
    sys.exit(main())
