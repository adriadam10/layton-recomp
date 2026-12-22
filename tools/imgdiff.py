"""Compare the screenshots two hidden runs have in common (tools/run.sh). Why with a tolerance: the 3D scenes of the
base are not repeatable to the byte (the same binary differs from itself in some hundred of 288 000 values).

Usage: python3 tools/imgdiff.py DIR_A DIR_B [PERCENT]   exit code 1 if a picture differs in more than PERCENT (0.1)"""

import pathlib
import sys


def pixels(path):
    data = path.read_bytes()
    width, height = map(int, data.split(b"\n", 2)[1].split())
    return data[-3 * width * height :]


a, b = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
limit = float(sys.argv[3]) if len(sys.argv) > 3 else 0.1
names = sorted(p.name for p in a.glob("shot_*.ppm") if (b / p.name).exists() and "hires" not in p.name)
bad = 0
for name in names:
    x, y = pixels(a / name), pixels(b / name)
    if x == y:
        continue
    diffs = [abs(i - j) for i, j in zip(x, y, strict=True)]
    percent = 100 * sum(v > 0 for v in diffs) / len(diffs)
    bad += percent > limit
    print(f"{'DIFFERENT' if percent > limit else 'noise'} {name}: {percent:.3f} % of values, at most {max(diffs)}")
print(f"{len(names)} pictures compared, {bad} different")
sys.exit(bad > 0 or not names)
