#!/usr/bin/env python3
"""How the code of another version of the game differs from the first one's: the stretches that are moved, by how much, and
the words that neither the move nor a branch to something moved explains.

Why: two regions of a game are often the same code with a few functions moved; this says so in seconds, and gives the
numbers of a line of games/versions.txt. Addresses are the first version's.
Usage: python3 tools/census/versiondiff.py DATA_FIRST DATA_OTHER     (two folders made by tools/extract.py)"""

import json
import struct
import sys
from pathlib import Path

WINDOW = 32  # words compared to say whether a shift holds
FARTHEST = 256  # words a stretch may move at a jump


def load(data: Path) -> tuple[list[int], dict]:
    code = (data / "code.bin").read_bytes()
    return list(struct.unpack(f"<{len(code) // 4}I", code[: len(code) & ~3])), json.loads((data / "info.json").read_text())


def alike(a: list[int], b: list[int], i: int, shift: int) -> float:
    """The part of a window that is the same, leaving out branches (they change when their target moves)."""
    same = total = 0
    for k in range(i, min(i + WINDOW, len(a))):
        if a[k] >> 25 & 7 == 5:
            continue
        total += 1
        same += 0 <= k + shift < len(b) and a[k] == b[k + shift]
    return same / total if total else 1.0


def stretches(a: list[int], b: list[int], text: int) -> list[tuple[int, int, int]]:
    """(from, to, words moved) of the text, in word indexes; only what moves."""
    out, shift, start, i = [], 0, 0, 0
    while i < text:
        if alike(a, b, i, shift) >= 0.5:
            i += WINDOW // 4
            continue
        near = min(range(shift - FARTHEST, shift + FARTHEST + 1), key=lambda s: (-alike(a, b, i + WINDOW, s), abs(s - shift)))
        if near == shift or alike(a, b, i + WINDOW, near) < 0.7:
            i += WINDOW // 4  # changed here, not moved
            continue
        # the point that leaves the fewest words different, the last one of those that are as good
        around = range(max(start, i - WINDOW), min(text, i + 2 * WINDOW))
        wrong = [a[k] != b[k + shift] for k in around], [a[k] != b[k + near] for k in around]
        cost = [sum(wrong[0][:n]) + sum(wrong[1][n:]) for n in range(len(around) + 1)]
        at = around.start + max(n for n, c in enumerate(cost) if c == min(cost))
        if shift:
            out.append((start, at, shift))
        shift, start, i = near, at, at
    return [*out, (start, text, shift)] if shift else out


def main() -> None:
    if len(sys.argv) != 3 or sys.argv[1] in ("-h", "--help"):
        sys.exit(__doc__)
    (a, first), (b, other) = load(Path(sys.argv[1])), load(Path(sys.argv[2]))
    print(f"{first['product_code']} ({first['program_id']}) and {other['product_code']} ({other['program_id']})")
    for part in ("text", "rodata", "data"):
        if first[part] != other[part]:
            print(f"{part} is not laid out the same: {first[part]} and {other[part]}")
    base, text = first["text"]["addr"], (first["text"]["size"] + 3) // 4
    moved = stretches(a, b, text)
    for start, end, by in moved:
        print(f"moved: {base + 4 * start:x} {base + 4 * end:x} {4 * by}")

    def at(address: int) -> int:
        k = (address - base) // 4
        return address + next((4 * by for start, end, by in moved if start <= k < end), 0)

    def target(word: int, address: int) -> int:
        return address + 8 + 4 * (((word & 0xFFFFFF) ^ 0x800000) - 0x800000)

    rest = []
    for k, x in enumerate(a):
        here = base + 4 * k
        there = at(here) if k < text else here
        y = b[(there - base) // 4] if (there - base) // 4 < len(b) else None
        if y is None or x == y or at(x) == y:
            continue
        if k < text and x >> 25 & 7 == 5 and x >> 24 == y >> 24 and at(target(x, here)) == target(y, there):
            continue
        rest.append((here, x, y))
    print(f"{len(rest)} words that no move explains" + (":" if rest else ""))
    for here, x, y in rest[:60]:
        print(f"  {here:x}  {x:08x}  {y:08x}")
    if len(rest) > 60:
        print(f"  and {len(rest) - 60} more: another build of the code, not the same one moved")


if __name__ == "__main__":
    main()
