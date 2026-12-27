"""The versions of the game (games/versions.txt), and the lists of functions of each one for the translator.

Why: the versions are the same code with a few functions moved, so one set of lists is kept, the first version's, and
moved for the others. Used by tools/prepare.py."""

from dataclasses import dataclass
from pathlib import Path

GAMES = Path(__file__).resolve().parents[1] / "games"
LISTS = ("functions.txt", "dispatched.txt")


@dataclass(frozen=True)
class Version:
    title: str
    code: str
    languages: tuple[int, ...]
    start: int = 0  # the stretch that is moved
    end: int = 0
    by: int = 0

    def at(self, address: int) -> int:
        """Where this version has what the first one has at this address."""
        return address + self.by if self.start <= address & ~1 < self.end else address


def load(path: Path = GAMES / "versions.txt") -> dict[str, Version]:
    out = {}
    for line in path.read_text().splitlines():
        if not (f := line.split("#")[0].split()):
            continue
        moved = (int(f[3], 16), int(f[4], 16), int(f[5])) if len(f) == 6 else ()
        out[f[0]] = Version(f[0], f[1], tuple(map(int, f[2].split(","))), *moved)
    return out


VERSIONS = load()
FIRST = next(iter(VERSIONS))


def lists(title: str, out: Path) -> list[Path]:
    """The translator's lists for a version, written to a folder: functions.txt and dispatched.txt."""
    version, paths = VERSIONS[title], []
    for name in LISTS:
        words = [line.split("#")[0].strip() for line in (GAMES / FIRST / name).read_text().splitlines()]
        paths.append(out / name)
        paths[-1].write_text("".join(f"0x{version.at(int(w, 16)):08x}\n" for w in words if w))
    return paths
