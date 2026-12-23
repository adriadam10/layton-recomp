#!/usr/bin/env python3
"""Pointer chains from the program's own data to an address, the same in several memory snapshots.

Why: a profile (runtime/profile.cpp) reads the game's state through "u32 0x3791e0 > 0x44 > 0x88", and an object found in one
snapshot is of no use without a way to it that holds from one moment to the next.
Usage: python3 tools/census/memchain.py ADDRESS SNAPSHOT... [--depth 3] [--reach 0x300] [--most 40]
SNAPSHOT: what comes before the address in the files' names, scratchpad/run/kb/mem_name for mem_name_0035a000.bin and the
others: those of RECOMP_MEMDUMP or of a MEMDUMP order (tools/live.sh). The chain printed goes in a value as it is."""

import argparse
import bisect
import glob
import json
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def load(prefix: str) -> dict[int, bytes]:
    regions = {}
    for f in glob.glob(glob.escape(prefix) + "_*.bin"):
        if m := re.fullmatch(re.escape(prefix) + r"_([0-9a-f]{8})\.bin", f):
            regions[int(m[1], 16)] = Path(f).read_bytes()
    if not regions:
        raise SystemExit(f"no files {prefix}_ADDRESS.bin")
    return regions


def read(regions: dict[int, bytes], at: int) -> int | None:
    for base, data in regions.items():
        if base <= at <= base + len(data) - 4:
            return struct.unpack_from("<I", data, at - base)[0]
    return None


def follow(regions: dict[int, bytes], at: int, offsets: tuple[int, ...]) -> int | None:
    for off in offsets:
        if (word := read(regions, at)) is None:
            return None
        at = word + off
    return at


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("address", type=lambda s: int(s, 16))
    p.add_argument("snapshots", nargs="+")
    p.add_argument("--depth", type=int, default=3)
    p.add_argument("--reach", type=lambda s: int(s, 0), default=0x300, help="how far into an object a step may go")
    p.add_argument("--most", type=int, default=40)
    args = p.parse_args()
    info = json.loads((ROOT / "data/layton/info.json").read_text())
    first, *others = [load(s) for s in args.snapshots]
    data = info["data"]["addr"]
    static = range(data, data + len(first[data]))
    spans = [(base, base + len(d)) for base, d in first.items()]
    pointers = sorted(
        (word, base + 4 * i)
        for base, d in first.items()
        for i, (word,) in enumerate(struct.iter_unpack("<I", d[: len(d) // 4 * 4]))
        if any(lo <= word < hi for lo, hi in spans)
    )
    words = [w for w, _ in pointers]
    front, seen, found = [(args.address, ())], {args.address}, 0
    for _ in range(args.depth):
        further = []
        for at, offsets in front:
            lo, hi = bisect.bisect_left(words, at - args.reach), bisect.bisect_right(words, at)
            for word, holder in reversed(pointers[lo:hi]):
                chain = (at - word, *offsets)
                if holder in static:
                    if all(follow(o, holder, chain) == args.address for o in others):
                        print(f"u32 {holder:#x}", *(f"> {off:#x}" for off in chain))
                        found += 1
                        if found >= args.most:
                            return
                elif holder not in seen:
                    seen.add(holder)
                    further.append((holder, chain))
        front = further
    if not found:
        raise SystemExit("none: try more --depth or --reach")


if __name__ == "__main__":
    main()
