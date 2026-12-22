"""One line per function: size, callees, PICA registers and string/literal constants it loads."""

import json, struct, sys, bisect
from collections import defaultdict

d = sys.argv[1]
want = [int(x, 16) for x in sys.argv[2:]]
info = json.load(open(d + "/info.json"))
b = open(d + "/code.bin", "rb").read()
base, ts = info["text"]["addr"], info["text"]["size"]
n = ts // 4
w = struct.unpack("<%dI" % n, b[: n * 4])
st = set()
cal = defaultdict(set)
for i, x in enumerate(w):
    if x >> 24 == 0xEB:
        t = base + 4 * i + 8 + (((x & 0xFFFFFF) ^ 0x800000) - 0x800000) * 4
        if base <= t < base + ts:
            st.add(t)
            cal[t].add(i)
    if x & 0xFFFF4000 == 0xE92D4000:
        st.add(base + 4 * i)
S = sorted(st)
fn = lambda a: S[bisect.bisect_right(S, a) - 1]
for f in want:
    e = S[bisect.bisect_right(S, f)] if f != S[-1] else base + ts
    out, lit, ind = [], [], 0
    for i in range((f - base) // 4, (e - base) // 4):
        x = w[i]
        if x >> 24 & 15 == 0xB and x >> 28 != 15:
            t = base + 4 * i + 8 + (((x & 0xFFFFFF) ^ 0x800000) - 0x800000) * 4
            if t not in out:
                out.append(t)
        if x & 0x0FFFFFF0 == 0x012FFF30:
            ind += 1
        if x & 0x0F7F0000 == 0x051F0000:
            a = i + 2 + (x & 0xFFF) // 4 * (1 if x >> 23 & 1 else -1)
            if 0 <= a < n and w[a] not in lit:
                lit.append(w[a])
    regs = [
        v & 0xFFFF
        for v in lit
        if v >> 16 & 15 and not v >> 28 & 7 and 0x40 <= v & 0xFFFF < 0x2E0
    ]
    print(
        "%X size=%d callers=%d(%s) ind=%d\n   calls %s\n   regs %s\n   lits %s"
        % (
            f,
            e - f,
            len(cal[f]),
            " ".join("%X" % x for x in sorted({fn(base + 4 * i) for i in cal[f]})[:6]),
            ind,
            " ".join("%X" % t for t in out[:24]),
            " ".join("%X" % r for r in regs[:30]),
            " ".join("%X" % v for v in lit if v & 0xFFFF not in regs)[:200],
        )
    )
