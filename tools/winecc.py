#!/usr/bin/env python3
"""The C compiler of a Windows package tried in Wine: zig for Windows cannot run there (its cache locks files with a form
of NtLockFile that Wine 11 does not have), so the same version of zig for Linux compiles instead, for Windows and with
the package's own libraries. What it makes is what the player's zig makes; that one is tried by the CI, on Windows.

Usage: python3 tools/winecc.py serve DIR ZIG LIB    outside Wine: does what is asked for in DIR, until it is killed
       python.exe tools/winecc.py DIR cc ARGS...    in Wine: the compiler (tools/prepare.py --cc)
tools/tryout.sh runs both."""

import json
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


def outside(arg: str) -> str:
    """An argument with its Z: path as Linux has it."""
    m = re.match(r'(@|-I|)"?[Zz]:([^"]*)', arg)
    return m[1] + m[2].replace("\\", "/") if m else arg


def compile_one(ask: Path, zig: str, lib: str) -> None:
    args = [outside(a) for a in json.loads(ask.read_text())]
    for a in args:
        if a.startswith("@"):
            rsp = Path(a[1:])
            rsp.write_text("\n".join(f'"{outside(x.strip(chr(34)))}"' for x in rsp.read_text().splitlines()))
    cache = str(ask.parent / "zig")
    env = {**os.environ, "ZIG_LIB_DIR": lib, "ZIG_GLOBAL_CACHE_DIR": cache, "ZIG_LOCAL_CACHE_DIR": cache}
    r = subprocess.run([zig, *args], capture_output=True, text=True, env=env)
    part = ask.with_suffix(".part")
    part.write_text(json.dumps([r.returncode, r.stdout + r.stderr]))
    part.replace(ask.with_suffix(".done"))


def serve(folder: Path, zig: str, lib: str) -> None:
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        while True:
            for ask in folder.glob("*.ask"):
                pool.submit(compile_one, ask.rename(ask.with_suffix(".doing")), zig, lib)
            time.sleep(0.05)


def ask(folder: Path, args: list[str]) -> int:
    part = folder / f"{os.getpid()}-{time.monotonic_ns()}.new"
    part.write_text(json.dumps(args))
    part.replace(part.with_suffix(".ask"))
    done = part.with_suffix(".done")
    while not done.exists():
        time.sleep(0.05)
    code, text = json.loads(done.read_text())
    sys.stderr.write(text)
    return code


if __name__ == "__main__":
    if sys.argv[1] == "serve":
        serve(Path(sys.argv[2]), *sys.argv[3:5])
    sys.exit(ask(Path(sys.argv[1]), sys.argv[2:]))
