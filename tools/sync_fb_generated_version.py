#!/usr/bin/env python3
"""
Rewrite static_assert in flatc-generated *_generated.h to match include/flatbuffers/base.h.
Call after flatc so any system flatc version does not break the build against vendored headers.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASE_H = ROOT / "include" / "flatbuffers" / "base.h"

RE_ASSERT = re.compile(
    r"static_assert\(FLATBUFFERS_VERSION_MAJOR == \d+\s*&&\s*"
    r"FLATBUFFERS_VERSION_MINOR == \d+\s*&&\s*"
    r"FLATBUFFERS_VERSION_REVISION == \d+\s*,\s*"
    r'"Non-compatible flatbuffers version included"\s*\)\s*;',
    re.MULTILINE | re.DOTALL,
)


def read_vendored_version():
    text = BASE_H.read_text(encoding="utf-8")
    ma = re.search(r"^#define\s+FLATBUFFERS_VERSION_MAJOR\s+(\d+)\s*$", text, re.MULTILINE)
    mi = re.search(r"^#define\s+FLATBUFFERS_VERSION_MINOR\s+(\d+)\s*$", text, re.MULTILINE)
    rv = re.search(r"^#define\s+FLATBUFFERS_VERSION_REVISION\s+(\d+)\s*$", text, re.MULTILINE)
    if not (ma and mi and rv):
        raise SystemExit("Could not parse FLATBUFFERS_VERSION_* from " + str(BASE_H))
    return ma.group(1), mi.group(1), rv.group(1)


def main():
    major, minor, revision = read_vendored_version()
    replacement = (
        "static_assert(FLATBUFFERS_VERSION_MAJOR == "
        + major
        + " &&\n              FLATBUFFERS_VERSION_MINOR == "
        + minor
        + " &&\n              FLATBUFFERS_VERSION_REVISION == "
        + revision
        + ',\n             "Non-compatible flatbuffers version included");'
    )
    for arg in sys.argv[1:]:
        p = Path(arg)
        if not p.is_file():
            print("skip (missing):", p, file=sys.stderr)
            continue
        text = p.read_text(encoding="utf-8")
        new_text, n = RE_ASSERT.subn(replacement, text, count=1)
        if n != 1:
            print("warn: no version assert patched in:", p, file=sys.stderr)
            continue
        p.write_text(new_text, encoding="utf-8")
        print("sync_fb_version:", p)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
