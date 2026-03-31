#!/usr/bin/env python3
"""Print absolute paths of .fbs files imported by a .sidl (one path per line)."""
import re
import pathlib
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: list_sidl_fbs_imports.py <file.sidl>", file=sys.stderr)
        return 2
    p = pathlib.Path(sys.argv[1]).resolve()
    text = p.read_text(encoding="utf-8")
    d = p.parent
    for m in re.finditer(r'import_fbs\s+"([^"]+)"', text):
        print((d / m.group(1)).resolve())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
