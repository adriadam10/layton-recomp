#!/usr/bin/env python3
"""Which of the game's scripts (XQ32) hold a text, in their tables once decompressed.

Why: screens and puzzles are scripts, and the names of their widgets say which one draws what and where else it is used.
Usage: python3 tools/census/scripttext.py DATA PATTERN     DATA: the extracted game; PATTERN: a regular expression
Prints each script's place in vs1.fa and the texts that match."""

import glob
import re
import struct
import sys
from concurrent.futures import ProcessPoolExecutor

import l5


def tables(script: bytes) -> bytes:
    """What decompresses at the offsets of its header (some in words), one after another."""
    head = struct.unpack_from("<14H", script, 4)
    out = b""
    for at in sorted({4 * x for x in head} | set(struct.unpack_from("<7I", script, 4))):
        if 0x18 <= at < len(script) - 4:
            try:
                out += l5.unpack(script[at:]) + b"\0"
            except Exception:  # noqa: BLE001 - a number of the header that is not an offset
                continue
    return out


def search(job: tuple[str, str, list]) -> tuple[int, list]:
    path, pattern, entries = job
    wanted, count, hits = re.compile(pattern.encode()), 0, []
    with open(path, "rb") as f:
        for index, off, size, *_ in entries:
            f.seek(off)
            for name, data in l5.leaves(f.read(size), str(index)):
                if data[:4] == b"XQ32":
                    count += 1
                    if found := sorted({t for t in tables(data).split(b"\0") if wanted.search(t)}):
                        hits.append((index, name, found))
    return count, hits


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    path = glob.glob(sys.argv[1] + "/romfs/**/vs1.fa", recursive=True)[0]
    with open(path, "rb") as f:
        entries = list(l5.archive(f.read()))
    with ProcessPoolExecutor(6) as pool:
        parts = list(pool.map(search, [(path, sys.argv[2], entries[k::48]) for k in range(48)]))
    for _, name, found in sorted(h for _, hits in parts for h in hits):
        print(name, *(t.decode("shift_jis", "replace") for t in found[:20]))
    print(sum(c for c, _ in parts), "scripts searched")


if __name__ == "__main__":
    main()
