"""Every kind of drawing state the engine sets, by the function that sets it.

Why: what the native renderer does not read shows up here, before a scene of the game needs it. The engine's own code
is what is read: constants shaped as the header of a graphics command (register, mask, count). Data addresses
(0x37xxxx) look the same and are left out.
Usage: python3 tools/census/state.py DATA generated/layton/funcs.txt"""

import bisect
import json
import re
import struct
import sys
from collections import defaultdict
from pathlib import Path

if len(sys.argv) != 3:
    sys.exit(__doc__)
data = Path(sys.argv[1])
text = json.loads((data / "info.json").read_text())["text"]
base, size = text["addr"], text["size"]
code = (data / "code.bin").read_bytes()
words = struct.unpack(f"<{size // 4}I", code[: size // 4 * 4])
lines = Path(sys.argv[2]).read_text().splitlines()
starts = sorted(int(line.split()[0], 16) for line in lines if re.match(r"[0-9a-f]+\b", line))
found = defaultdict(set)
for i, x in enumerate(words):
    if x & 0x0F7F0000 not in (0x051F0000, 0x059F0000):  # ldr rX, [pc, +-n]
        continue
    offset = x & 0xFFF
    at = 4 * i + 8 + (offset if x >> 23 & 1 else -offset)
    if not 0 <= at < size - 3 or at % 4:
        continue
    header = words[at // 4]
    register = header & 0xFFFF
    if 0x40 <= register < 0x300 and header >> 16 & 15 and not header >> 28 & 7 and header >> 16 != 0x37:
        found[register].add(starts[bisect.bisect_right(starts, base + 4 * i) - 1])
for register in sorted(found):
    print(f"{register:03X}", " ".join(f"{f:X}" for f in sorted(found[register])))
