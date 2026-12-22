#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["capstone"]
# ///
"""Disassemble whole functions of the game, with the constants they load resolved.

Why: reading the engine needs entire functions, and tools/disasm.py takes a number of instructions.
Usage: tools/census/disfn.py ADDRESS...   (data/layton and generated/layton/funcs.txt must exist)"""

import bisect
import json
import re
import struct
import sys
from pathlib import Path

from capstone import CS_ARCH_ARM, CS_MODE_ARM, Cs

ROOT = Path(__file__).resolve().parents[2]
LONGEST = 6000  # bytes shown of a function


def main() -> None:
    if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help"):
        sys.exit(__doc__)
    base = json.loads((ROOT / "data/layton/info.json").read_text())["text"]["addr"]
    code = (ROOT / "data/layton/code.bin").read_bytes()
    lines = (ROOT / "generated/layton/funcs.txt").read_text().splitlines()
    starts = sorted(int(line.split()[0], 16) for line in lines if re.match(r"[0-9a-fA-F]+\b", line))
    md = Cs(CS_ARCH_ARM, CS_MODE_ARM)
    md.skipdata = True
    for arg in sys.argv[1:]:
        start = int(arg, 16)
        k = bisect.bisect_right(starts, start)
        end = min(starts[k] if k < len(starts) else start + 400, start + LONGEST)
        print(f"== {start:x}, {end - start} bytes")
        for ins in md.disasm(code[start - base : end - base], start):
            ops = ins.op_str
            if m := re.search(r"\[pc(?:, #(-?\w+))?\]", ops):
                at = ins.address + 8 + int(m[1] or "0", 0) - base
                if 0 <= at < len(code) - 4:
                    ops = ops.replace(m[0], f"={struct.unpack_from('<I', code, at)[0]:x}")
            print(f"{ins.address:x} {ins.mnemonic} {ops}")


if __name__ == "__main__":
    main()
