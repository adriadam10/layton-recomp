"""Functions of code.bin that load PICA200 command headers as constants: where the game builds its GPU command lists."""

import bisect
import json
import struct
import sys
from collections import defaultdict

d = sys.argv[1]
info = json.load(open(d + "/info.json"))
b = open(d + "/code.bin", "rb").read()
base, tsize = info["text"]["addr"], info["text"]["size"]
n = tsize // 4
w = struct.unpack("<%dI" % n, b[: n * 4])
starts = set()
callers = defaultdict(set)
for i, x in enumerate(w):
    if x >> 24 == 0xEB:
        t = base + 4 * i + 8 + (((x & 0xFFFFFF) ^ 0x800000) - 0x800000) * 4
        if base <= t < base + tsize:
            starts.add(t)
            callers[t].add(base + 4 * i)
    if x & 0xFFFF4000 == 0xE92D4000:
        starts.add(base + 4 * i)
S = sorted(starts)
fn = lambda a: S[bisect.bisect_right(S, a) - 1]
use = defaultdict(set)
for i, x in enumerate(w):
    if x & 0x0F7F0000 == 0x051F0000:
        a = i + 2 + (x & 0xFFF) // 4 * (1 if x >> 23 & 1 else -1)
        if 0 <= a < n:
            v = w[a]
            reg, m = v & 0xFFFF, v >> 16 & 15
            if 0x40 <= reg < 0x2E0 and m and not v >> 28 & 7:
                use[fn(base + 4 * i)].add(reg)
use = {f: r for f, r in use.items() if len(r) >= 2 or r & {0x22E, 0x22F, 0x2C0, 0x2CB}}
print(
    len(use),
    "functions build command lists;",
    sum(1 for r in use.values() if r & {0x22E, 0x22F}),
    "issue draws",
)
for f, r in sorted(use.items(), key=lambda k: -len(k[1])):
    print(
        "%08X callers=%d regs=%d %s%s"
        % (
            f,
            len(callers[f]),
            len(r),
            "DRAW " if r & {0x22E, 0x22F} else "",
            " ".join(f"{x:X}" for x in sorted(r)[:9]),
        )
    )
