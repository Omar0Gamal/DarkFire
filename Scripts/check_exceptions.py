"""Enforce the no-exceptions rule (Docs/conventions.md) in first-party code.

Fails on any `catch (...)`, and on `throw` outside the allow-list. Third-party exceptions (nlohmann::json,
std::filesystem without error_code) may still be caught by type at the boundary, and must be logged or returned
as a df::Result.

Usage:
    python Scripts/check_exceptions.py
"""

import re
import subprocess
import sys

SOURCE_DIRS = ["Engine", "Editor", "Player", "Tests", "Tools", "Templates"]
# The global operator new must report failure with std::bad_alloc; that is required by the C++ standard.
THROW_ALLOWED = {"Engine/Core/Memory/GlobalNewDelete.cpp"}
CATCH_ALL = re.compile(r"\bcatch\s*\(\s*\.\.\.\s*\)")
THROW = re.compile(r"\bthrow\b")
LINE_COMMENT = re.compile(r"//.*$")
STRING = re.compile(r'"(?:\\.|[^"\\])*"')


def main():
    files = subprocess.run(["git", "ls-files", *SOURCE_DIRS], capture_output=True, text=True, check=True).stdout
    problems = []
    for path in files.splitlines():
        if not re.search(r"\.(h|hpp|cpp|inl)$", path):
            continue
        with open(path, encoding="utf-8", errors="replace") as handle:
            for number, line in enumerate(handle, 1):
                code = LINE_COMMENT.sub("", STRING.sub('""', line))
                if CATCH_ALL.search(code):
                    problems.append(f"{path}:{number}: catch (...) is not allowed; catch the specific exception type")
                if THROW.search(code) and path not in THROW_ALLOWED:
                    problems.append(f"{path}:{number}: throw is not allowed; return a df::Result")
    for problem in problems:
        print(problem)
    print(f"[exceptions] {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
