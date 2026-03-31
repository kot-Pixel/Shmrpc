#!/usr/bin/env python3
"""Print the first `interface Name` from a .sidl (must match sidlc naming of .gen.hpp)."""
import re
import pathlib
import sys

INTERFACE_RE = re.compile(r"^\s*interface\s+([A-Za-z_]\w*)\s*\{\s*$", re.MULTILINE)


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: get_sidl_interface_name.py <file.sidl>", file=sys.stderr)
        return 2
    text = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
    m = INTERFACE_RE.search(text)
    if not m:
        print("get_sidl_interface_name: no interface declaration found", file=sys.stderr)
        return 1
    print(m.group(1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
