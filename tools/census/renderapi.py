"""The game's graphics API: every method called on the engine's global renderer (0x39FAF0), the thin wrapper that calls
it, the object fields it reads and writes, and what it calls. Why: the native GPU replaces these methods.

Usage: uv run --no-project --with capstone python tools/census/renderapi.py DATA > table.tsv"""

import bisect
import json
import re
import struct
import sys
from collections import defaultdict

from capstone import CS_ARCH_ARM, CS_MODE_ARM, Cs

GLOBAL = 0x39FAF0
data = sys.argv[1]
with open(data + "/info.json") as f:
    info = json.load(f)
with open(data + "/code.bin", "rb") as f:
    code = f.read()
base, size = info["text"]["addr"], info["text"]["size"]
words = struct.unpack(f"<{size // 4}I", code[: size // 4 * 4])
md = Cs(CS_ARCH_ARM, CS_MODE_ARM)
md.skipdata = True


def target(i):
    return base + 4 * i + 8 + (((words[i] & 0xFFFFFF) ^ 0x800000) - 0x800000) * 4


starts, callers = {base}, defaultdict(set)
for i, x in enumerate(words):
    if x >> 24 == 0xEB and base <= target(i) < base + size:
        starts.add(target(i))
        callers[target(i)].add(base + 4 * i)
    if x & 0xFFFF4000 == 0xE92D4000:
        starts.add(base + 4 * i)
order = sorted(starts)


def start_of(a):
    return order[bisect.bisect_right(order, a) - 1]


def body(f):
    k = bisect.bisect_right(order, f)
    end = order[k] if k < len(order) else base + size
    return list(md.disasm(code[f - base : end - base], f))


def fields(f):
    """Offsets from r0 (the renderer) read and written, following copies and add rX, r0, #n."""
    off, rd, wr = {"r0": 0}, set(), set()
    for ins in body(f):
        ops = ins.op_str.replace(" ", "")
        m = ins.mnemonic
        if (q := re.match(r"(\w+),(\w+)$", ops)) and m == "mov" and q[2] in off:
            off[q[1]] = off[q[2]]
        elif (q := re.match(r"(\w+),(\w+),#(\w+)$", ops)) and m == "add" and q[2] in off:
            off[q[1]] = off[q[2]] + int(q[3], 0)
        elif q := re.match(r"(\w+),\[(\w+)(?:,#(\w+))?\]", ops):
            if q[2] in off:
                (wr if m.startswith(("str", "vstr")) else rd).add(off[q[2]] + int(q[3] or "0", 0))
            if m.startswith("ldr"):
                off.pop(q[1], None)
        elif m in ("bl", "blx"):
            for r in ("r0", "r1", "r2", "r3", "ip"):
                off.pop(r, None)
        elif ops and not m.startswith(("cmp", "tst", "b", "push", "str")):
            off.pop(ops.split(",")[0], None)
    return rd, wr


methods = defaultdict(set)
for i, x in enumerate(words):
    if x & 0x0F7F0000 != 0x051F0000 or x >> 12 & 15:
        continue
    j = i + 2 + (x & 0xFFF) // 4 * (1 if x >> 23 & 1 else -1)
    if not 0 <= j < len(words) or words[j] != GLOBAL:
        continue
    for k in range(i + 1, min(i + 8, len(words))):  # ldr r0, =GLOBAL ... b/bl METHOD
        y = words[k]
        if y >> 24 in (0xEA, 0xEB) and base <= target(k) < base + size:
            methods[target(k)].add(start_of(base + 4 * i))
            break
        if y & 0x0C50F000 == 0x04100000:  # r0 reloaded
            break
print("method\tbytes\tcallers\twrappers\twrites\treads\tcalls")
for f in sorted(methods):
    rd, wr = fields(f)
    calls = sorted({int(i.op_str[1:], 16) for i in body(f) if i.mnemonic in ("bl", "b") and i.op_str[0] == "#"} & starts - {f})
    out = [
        f"{f:X}",
        str(sum(i.size for i in body(f))),
        str(len(callers[f])),
        " ".join(f"{x:X}" for x in sorted(methods[f])[:5]),
        " ".join(f"{x:X}" for x in sorted(wr)[:12]),
        " ".join(f"{x:X}" for x in sorted(rd)[:10]),
        " ".join(f"{x:X}" for x in calls[:8]),
    ]
    print("\t".join(out))
