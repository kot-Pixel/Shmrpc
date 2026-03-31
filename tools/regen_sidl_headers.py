#!/usr/bin/env python3
"""
Regenerate all SIDL -> C++ headers into include/ (IEchoService.gen.hpp, IMyService.gen.hpp, ...).

Usage (from repo root):
  python3 tools/regen_sidl_headers.py

Requires Python 3.6+. CMake uses the same sidl/sidlc.py per target shmrpc_gen_*.
"""

import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SIDLC = ROOT / "sidl" / "sidlc.py"
OUT = ROOT / "include"

TASKS = [
    ROOT / "rpc" / "echo.sidl",
    ROOT / "rpc" / "my_service.sidl",
]


def main():
    if not SIDLC.is_file():
        print("sidlc not found:", SIDLC, file=sys.stderr)
        return 2
    OUT.mkdir(parents=True, exist_ok=True)
    exe = sys.executable
    for sidl in TASKS:
        if not sidl.is_file():
            print("skip (missing):", sidl, file=sys.stderr)
            continue
        cmd = [exe, str(SIDLC), str(sidl), "--cpp-out", str(OUT)]
        print("+", " ".join(cmd), flush=True)
        subprocess.check_call(cmd, cwd=str(ROOT))
    print("regen_sidl_headers: OK ->", OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
