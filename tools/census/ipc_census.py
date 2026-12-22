"""Static census of SVCs and IPC command headers in an extracted 3DS code.bin (nathsou's tools/extract.py)."""

import glob
import json
import os
import re
import struct
import sys
from collections import Counter

from capstone import CS_ARCH_ARM, CS_MODE_ARM, Cs

d, rt = sys.argv[1], sys.argv[2]
info = json.load(open(d + "/info.json"))
code = open(d + "/code.bin", "rb").read()
base, size = info["text"]["addr"], info["text"]["size"]
w = struct.unpack("<%dI" % (size // 4), code[: size // 4 * 4])
md = Cs(CS_ARCH_ARM, CS_MODE_ARM)
svcs = Counter()
hdr = {}


def ror(v, n):
    n &= 31
    return ((v >> n) | (v << (32 - n))) & 0xFFFFFFFF


for i, x in enumerate(w):
    if x & 0x0FFFFF00 == 0x0F000000 and x >> 28 == 14:
        svcs[x & 0xFF] += 1
    if x & 0x0FFF0FFF != 0x0E1D0F70 or x >> 28 != 14:
        continue  # mrc p15,0,rT,c13,c0,3
    regs = {}
    ptr80 = {}
    tls = {(x >> 12) & 15}
    for j in range(max(0, i - 12), min(i + 40, len(w))):
        y = w[j]
        pc = base + 4 * j
        for ins in md.disasm(struct.pack("<I", y), pc):
            o = ins.op_str.replace(" ", "")
            m = ins.mnemonic
            if m == "ldr" and (q := re.fullmatch(r"(\w+),\[pc(?:,#(-?\w+))?\]", o)):
                a = (pc + 8 + int(q[2] or "0", 0) - base) // 4
                if 0 <= a < len(w):
                    regs[q[1]] = w[a]
            elif m == "mov" and (q := re.fullmatch(r"(\w+),#(-?\w+)", o)):
                regs[q[1]] = int(q[2], 0)
            elif (
                m in ("add", "orr")
                and (q := re.fullmatch(r"(\w+),(\w+),#(\w+)", o))
                and q[2] in regs
            ):
                regs[q[1]] = regs[q[2]] + int(q[3], 0)
            elif (
                m == "str"
                and j > i
                and (q := re.fullmatch(r"(\w+),\[(\w+),#0x80\]!?", o))
                and q[1] in regs
            ):
                hdr.setdefault(regs[q[1]], pc)
print("SVC", " ".join("%02X:%d" % k for k in sorted(svcs.items())))
src = {
    os.path.basename(p): open(p).read()
    for p in glob.glob(rt + "/runtime/services/*.cpp")
    + glob.glob(rt + "/runtime/service.cpp")
}


def ok(h):
    pats = [f"0x{h:08X}", f"0x{h:08x}"]
    f = [n for n, s in src.items() if any(p.lower() in s.lower() for p in pats)]
    g = [n for n, s in src.items() if re.search(r"case 0x0*%X\b" % (h >> 16), s, re.IGNORECASE)]
    return ("exact " + ",".join(f)) if f else ("id? " + ",".join(g)) if g else "NONE"


print(len(hdr), "headers")
for h in sorted(hdr):
    print(f"{h:08X} at {hdr[h]:08X} {ok(h)}")
