#!/usr/bin/env python3
"""
check_config_usage.py — fail when a setting in include/config/ is never read.

A setting is a #define or constexpr constant. It counts as used when firmware
code (src/, include/, lib/) names it, directly or through another used
setting. Comments, strings and tests do not count.

To keep a setting nothing reads, give the reason on its line:
    #define SPARE_PIN 5  // unused-ok: free header pin

Usage:
    check_config_usage.py            check the tracked files on disk
    check_config_usage.py --staged   check what is about to be committed
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

CONFIG_DIR = "include/config/"
CODE_DIRS = ("src", "include", "lib")
CODE_SUFFIXES = (".h", ".hpp", ".c", ".cpp", ".ino")

# Comments and literals, matched together so "//" inside a string is safe.
NON_CODE = re.compile(
    r'R"(?P<tag>[^()\s\\]*)\(.*?\)(?P=tag)"'
    r'|"(?:\\.|[^"\\\n])*"'
    r"|'(?:\\.|[^'\\\n])*'"
    r"|//[^\n]*"
    r"|/\*.*?\*/",
    re.DOTALL,
)
DEFINE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(\w+)(.*)$", re.MULTILINE)
CONSTEXPR = re.compile(r"\bconstexpr\b[^;={(]*?\b(\w+)\s*([={\[][^;]*);")
UNDEF = re.compile(r"^[ \t]*#[ \t]*undef\b.*$", re.MULTILINE)
INCLUDE_GUARD = re.compile(
    r"#[ \t]*ifndef[ \t]+(\w+)\s+#[ \t]*define[ \t]+\1\b"
)
IDENTIFIER = re.compile(r"[A-Za-z_]\w*")
EXEMPT = re.compile(r"/[/*].*\bunused-ok:[ \t]*\S")


class Setting(NamedTuple):
    path: str
    line: int
    value_names: set[str]
    exempt: bool


def git(*args: str, stdin: bytes | None = None) -> bytes:
    return subprocess.run(
        ("git", *args), input=stdin, stdout=subprocess.PIPE, check=True
    ).stdout


def read_staged(paths: list[str]) -> dict[str, str]:
    """Read the index version of each path through one git process."""
    request = "".join(f":{path}\n" for path in paths).encode()
    output = git("cat-file", "--batch", stdin=request)
    sources = {}
    offset = 0
    for path in paths:
        header_end = output.index(b"\n", offset)
        size = int(output[offset:header_end].split()[-1])
        start = header_end + 1
        sources[path] = output[start : start + size].decode(errors="replace")
        offset = start + size + 1  # a newline follows each blob
    return sources


def read_sources(staged: bool) -> dict[str, str]:
    listed = git("ls-files", "-z", "--", *CODE_DIRS).decode().split("\0")
    paths = [path for path in listed if path.endswith(CODE_SUFFIXES)]
    if staged:
        return read_staged(paths)
    return {
        path: Path(path).read_text(errors="replace")
        for path in paths
        if Path(path).is_file()
    }


def strip_non_code(text: str) -> str:
    """Blank comments and literals, keeping line numbers unchanged."""
    return NON_CODE.sub(lambda m: " " + "\n" * m.group().count("\n"), text)


def names_in(code: str) -> set[str]:
    return set(IDENTIFIER.findall(code))


def parse_config(path: str, text: str) -> tuple[dict[str, Setting], set[str]]:
    """Return a header's settings and the names its other code reads."""
    code = strip_non_code(text)
    # Join continued lines; the padding keeps later line numbers right.
    code = re.sub(
        r"(?:[^\n]*\\\n)+[^\n]*",
        lambda m: m.group().replace("\\\n", " ")
        + "\n" * m.group().count("\n"),
        code,
    )
    guard = INCLUDE_GUARD.search(code)
    guard_name = guard.group(1) if guard else None
    lines = text.splitlines()
    settings: dict[str, Setting] = {}

    def record(match: re.Match[str]) -> str:
        name, value = match.groups()
        line = code.count("\n", 0, match.start(1)) + 1
        if name != guard_name:
            earlier = settings.get(name)
            value_names = names_in(value)
            exempt = bool(EXEMPT.search(lines[line - 1]))
            if earlier:  # defined again in another #if branch
                value_names |= earlier.value_names
                exempt = exempt or earlier.exempt
                line = earlier.line
            settings[name] = Setting(path, line, value_names, exempt)
        return "\n" * match.group().count("\n")

    # record() keeps newlines, so line numbers hold for the second pass.
    code = DEFINE.sub(record, code)
    code = CONSTEXPR.sub(record, code)
    return settings, names_in(UNDEF.sub("", code)) - {guard_name}


def find_unused(sources: dict[str, str]) -> dict[str, Setting]:
    settings: dict[str, Setting] = {}
    read_names: set[str] = set()
    for path, text in sources.items():
        if path.startswith(CONFIG_DIR):
            found, names = parse_config(path, text)
            settings.update(found)
            read_names |= names
            continue
        code = UNDEF.sub("", strip_non_code(text))
        # Redefining a name is not a read, but its value counts.
        read_names |= names_in(DEFINE.sub(r"\2", code))

    pending = [
        name
        for name, setting in settings.items()
        if name in read_names or setting.exempt
    ]
    used: set[str] = set()
    while pending:
        name = pending.pop()
        if name in used:
            continue
        used.add(name)
        pending.extend(settings[name].value_names & settings.keys())
    return {n: s for n, s in settings.items() if n not in used}


def main() -> int:
    parser = argparse.ArgumentParser(description="Find unused settings.")
    parser.add_argument(
        "--staged", action="store_true", help="check the git index"
    )
    args = parser.parse_args()

    unused = find_unused(read_sources(args.staged))
    if not unused:
        return 0

    print("Config settings that no firmware code reads:", file=sys.stderr)
    for name, setting in unused.items():
        print(f"  {setting.path}:{setting.line}: {name}", file=sys.stderr)
    print(
        "Use each one, delete its definition, or end its line with\n"
        "  // unused-ok: <reason>",
        file=sys.stderr,
    )
    return 1


if __name__ == "__main__":
    sys.exit(main())
