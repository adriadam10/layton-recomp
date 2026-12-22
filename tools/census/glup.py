"""Walk up the direct-call graph from the command-list builders: how many functions sit at each level above them."""

import bisect
import json
import struct
import sys
from collections import defaultdict

d = sys.argv[1]
roots = [int(x, 16) for x in sys.argv[2:]]
info = json.load(open(d + "/info.json"))
b = open(d + "/code.bin", "rb").read()
base, tsize = info["text"]["addr"], info["text"]["size"]
n = tsize // 4
w = struct.unpack("<%dI" % n, b[: n * 4])
starts = set()
calls = []
for i, x in enumerate(w):
    if x >> 24 & 0xF in (0xA, 0xB) and x >> 28 != 15:
        t = base + 4 * i + 8 + (((x & 0xFFFFFF) ^ 0x800000) - 0x800000) * 4
        if base <= t < base + tsize:
            calls.append((base + 4 * i, t))
            if x >> 24 & 0xF == 0xB:
                starts.add(t)
    if x & 0xFFFF4000 == 0xE92D4000:
        starts.add(base + 4 * i)
S = sorted(starts)
fn = lambda a: S[bisect.bisect_right(S, a) - 1]
up = defaultdict(set)
for a, t in calls:
    f = fn(a)
    if t in starts and f != t:
        up[t].add(f)
allw = set(struct.unpack("<%dI" % (len(b) // 4), b[: len(b) // 4 * 4]))
seen = set(roots)
lvl = set(roots)
for k in range(9):
    print(
        k,
        len(lvl),
        " ".join("{:X}{}".format(f, "*" if f in allw else "") for f in sorted(lvl)[:22]),
    )
    lvl = {c for f in lvl for c in up[f]} - seen
    seen |= lvl
    if not lvl:
        break
