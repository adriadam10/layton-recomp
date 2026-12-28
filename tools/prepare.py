#!/usr/bin/env python3
"""Build the game on the player's PC from their own copy: extract it, translate its code to C, its vertex programs to
SPIR-V, and compile both into layton.so (layton.dll on Windows). Nothing of the game is in the package, so this runs once
before playing.

Why a script and not steps in a README: RecompLauncher runs it ("prepare" in recomplauncher.json) and reads its lines:
`progress <0-1> <text>`, and `wrong-input game <why>` for a copy that is not the right one. The package carries the
Python that runs it and zig as the C compiler (tools/package.py), so the player installs nothing.

Usage: layton-recomp --prepare [--game=FILE] [--data DIR] [--again]
       python3 tools/prepare.py --program build/layton-recomp --cc clang --game=FILE --data DIR   (from a source tree)
FILE is a decrypted .3ds, .cci, .cxi or .cia; without it, the game kept in DIR/game by an earlier run is built again.
DIR: see app_data_dir() in runtime/platform_posix.cpp and platform_windows.cpp. It leaves game/, layton.so, build.json,
ready (written last) and logs/setup.log."""

import argparse
import contextlib
import ctypes
import hashlib
import json
import lzma
import os
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

import versions

ROOT = Path(__file__).resolve().parents[1]  # the repository, or setup/src in a package
NEEDED = "It has to be Professor Layton vs. Phoenix Wright: Ace Attorney, European or American (CTR-P-AVSZ, CTR-P-AVSP or CTR-P-AVSE), decrypted."
WINDOWS = os.name == "nt"
MODULE = "layton.dll" if WINDOWS else "layton.so"
FLAGS = ["-O2", "-w", "-ffp-contract=off", "-fno-strict-aliasing", "-std=gnu11", *([] if WINDOWS else ["-fPIC"])]
TARGET = "x86_64-windows-gnu" if WINDOWS else "x86_64-linux-gnu.2.31"  # (no newer glibc than the program asks for)
# A Windows module names the program its symbols come from: this library, made with the program, does it
IMPORTS = ROOT.parent / "liblayton-recomp.dll.a"
PROFILE = ROOT / "tools/game.profdata.xz"  # how often each function of the game ran (tools/pgo.py)
VERSION = ROOT.parent / "VERSION"  # the package's; the program compares it with the one in "ready"
HIDDEN = {"creationflags": subprocess.CREATE_NO_WINDOW} if WINDOWS else {}  # no console window for each step
JOB_MIB = 700  # memory a compile job may take (measured: the peak of the largest file)


class Failed(Exception):
    """A step that did not work, said in words for the player."""


class WrongInput(Failed):
    pass


def say(done: float, text: str) -> None:
    print(f"progress {done:.3f} {text}", flush=True)


def data_dir() -> Path:
    if d := os.environ.get("RECOMPLAUNCHER_DATA"):
        return Path(d)
    if WINDOWS:
        return Path(os.environ.get("LOCALAPPDATA") or ".") / "layton-recomp"
    return Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share") / "layton-recomp"


def header(game: Path) -> bytes:
    """The NCCH header of a copy: says which title it is and whether it is encrypted."""
    try:
        with open(game, "rb") as f:
            head = f.read(0x200)
            if head[:4] == b"\x20\x20\x00\x00":  # .cia: extract.py reads its parts
                return b""
            if head[0x100:0x104] == b"NCSD":
                f.seek(int.from_bytes(head[0x120:0x124], "little") * 0x200)
                head = f.read(0x200)
    except OSError as e:
        raise WrongInput("The file cannot be read.") from e
    if head[0x100:0x104] != b"NCCH":
        raise WrongInput(f"This is not a 3DS game file. {NEEDED}")
    title = f"{int.from_bytes(head[0x118:0x120], 'little'):016x}"
    if title not in versions.VERSIONS:
        raise WrongInput(f"This is another game or another region. {NEEDED}")
    if not head[0x18F] & 4:
        raise WrongInput(f"This copy is encrypted. {NEEDED}")
    return head


def sources_id() -> str:
    """What the build depends on besides the copy: a package with the same sources need not build again."""
    h = hashlib.sha256(" ".join(FLAGS).encode())
    for d in ("tools", "games", "runtime"):
        for p in sorted((ROOT / d).rglob("*")):
            if p.suffix in (".py", ".txt", ".h") and "test" not in p.name and p.name != "profile.txt":
                h.update(str(p.relative_to(ROOT)).encode() + b"\0" + p.read_bytes())
    if PROFILE.exists():
        h.update(PROFILE.read_bytes())
    return h.hexdigest()


def run(cmd: list, log, line=None, env: dict | None = None) -> None:
    """A step; its output goes to the log, and each line to line()."""
    print("$", *cmd, file=log, flush=True)
    p = subprocess.Popen(
        [str(c) for c in cmd], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, **HIDDEN
    )
    tail: list[str] = []
    for text in p.stdout:
        log.write(text)
        if line:
            line(text)
        tail = [*tail[-7:], text]
    if p.wait():
        raise Failed("".join(tail).strip() or f"{cmd[0]} stopped with code {p.returncode}")


def capped_mib(cgroup: str = "/proc/self/cgroup", root: str = "/sys/fs/cgroup") -> int | None:
    """The smallest memory limit on this process (a container's, a systemd unit's), or None."""
    try:
        path = next(s for s in Path(cgroup).read_text().splitlines() if s.startswith("0::"))[3:].strip("/")
    except (OSError, StopIteration):
        return None
    limits = []
    here = Path(root) / path
    for folder in (here, *here.parents):
        try:
            limits.append(int((folder / "memory.max").read_text()) >> 20)
        except (OSError, ValueError):  # not there, or "max"
            pass
        if folder == Path(root):
            break
    return min(limits, default=None)


def free_mib() -> int:
    if not WINDOWS:
        free = next(int(s.split()[1]) for s in open("/proc/meminfo") if s.startswith("MemAvailable")) // 1024
        cap = capped_mib()
        return free if cap is None else min(free, cap)
    status = (ctypes.c_uint64 * 8)(64)  # MEMORYSTATUSEX: its size and the load, total, available...
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(status):
        return 0
    return status[2] >> 20


def jobs() -> int:
    cpus = (os.cpu_count() or 1) if WINDOWS else len(os.sched_getaffinity(0))
    return max(1, min(cpus, free_mib() // JOB_MIB))


def put(new: Path, out: Path) -> None:
    """NEW as OUT, also while a program that is still open uses the old one: Windows does not replace a library in use, but lets it be
    renamed. After an update asked for from the game, that is the version before, which stays until this one is closed."""
    for old in out.parent.glob(f"{out.name}.old*"):
        with contextlib.suppress(OSError):  # (still in use)
            old.unlink()
    try:
        new.replace(out)
    except PermissionError:
        out.rename(out.with_name(f"{out.name}.old{os.getpid()}"))
        new.replace(out)


def with_profile(cc: list[str], folder: Path, env: dict, log) -> tuple[list, list]:
    """The flags that compile and link the game with its trained profile: the paths that run are laid out straight and kept together.
    Tried first on an empty file: gcc and a clang older than the profile's cannot read it, and the game is then made without."""
    if not PROFILE.exists():
        return [], []
    try:
        (folder / "game.profdata").write_bytes(lzma.decompress(PROFILE.read_bytes()))
        why = ""
    except (OSError, lzma.LZMAError) as e:
        why = str(e)
    use, empty = [f"-fprofile-instr-use={folder / 'game.profdata'}"], folder / "empty.h"
    if not why:
        empty.write_text("")
        cmd = [*cc, *use, "-x", "c", "-c", str(empty), "-o", str(folder / "empty.out")]
        why = subprocess.run(cmd, capture_output=True, text=True, env=env, **HIDDEN).stderr.strip()
    print(f"profile: not used: {why[-300:]}" if why else "profile: used", file=log)
    if why:
        return [], []
    if WINDOWS:  # (there clang names what runs only when each function has its section, and the linker sorts them by name)
        return [*use, "-ffunction-sections"], []
    (folder / "hot.ld").write_text("SECTIONS { .text.hot : { *(.text.hot .text.hot.*) } } INSERT BEFORE .text;\n")
    return use, [f"-Wl,-T,{folder / 'hot.ld'}"]  # (zig refuses -z keep-text-section-prefix, which would do the same)


def compile_code(cc: list[str], gen: Path, out: Path, log, env: dict) -> None:
    use, hot = with_profile(cc, gen, env, log)
    files = sorted(gen.glob("*.c"), key=lambda p: -p.stat().st_size)  # the largest first, so none is left for the end
    total, done = sum(p.stat().st_size for p in files), 0
    include = ["-I", ROOT / "runtime", "-I", gen]

    def one(src: Path) -> tuple[Path, subprocess.CompletedProcess]:
        cmd = [*cc, *FLAGS, *use, *include, "-c", src, "-o", src.with_suffix(".o")]
        return src, subprocess.run([str(c) for c in cmd], capture_output=True, text=True, env=env, **HIDDEN)

    with ThreadPoolExecutor(jobs()) as pool:
        for f in as_completed([pool.submit(one, p) for p in files]):
            src, r = f.result()
            if r.returncode:
                pool.shutdown(cancel_futures=True)
                log.write(r.stderr)
                why = "there was not enough memory" if r.returncode < 0 else r.stderr.strip()[-600:]
                raise Failed(f"{src.name} did not compile: {why}")
            done += src.stat().st_size
            say(0.3 + 0.68 * done / total, "Compiling the game's code")
    part = gen / out.name  # (on Windows a .lib is left next to it)
    link = ["-shared", *hot, *(p.with_suffix(".o") for p in files), "-o", part]
    link += [IMPORTS, "-s"] if WINDOWS else ["-Wl,-Bsymbolic", "-Wl,-z,undefs"]
    listing = gen / "link.rsp"  # (a backslash escapes in it)
    listing.write_text("\n".join(f'"{x.as_posix() if isinstance(x, Path) else x}"' for x in link))
    run([*cc, f"@{listing}"], log, env=env)
    put(part, out)


def build(args: argparse.Namespace, log) -> None:
    data, game = args.data, args.data / "game"
    head = header(args.game) if args.game else None
    if head is None and not (game / "info.json").exists():
        raise WrongInput(f"Choose your copy of the game. {NEEDED}")
    want = {"sources": sources_id()}
    made = data / "build.json"
    version = VERSION.read_text() if VERSION.exists() else ""
    old = json.loads(made.read_text()) if made.exists() and (data / "ready").exists() else {}
    want["copy"] = hashlib.sha256(head).hexdigest() if head else old.get("copy", "")
    if not args.again and old == want and (data / MODULE).exists() and (game / "romfs.bin").exists():
        (data / "ready").write_text(version)
        say(1, "Already built")
        return
    (data / "ready").unlink(missing_ok=True)

    work = data / "cache/build"
    shutil.rmtree(work, ignore_errors=True)
    gen = work / "generated"
    gen.mkdir(parents=True)
    python = [sys.executable, "-Es", "-Xutf8"]
    if args.game:
        say(0.0, "Copying the game's files")
        shutil.rmtree(game, ignore_errors=True)

        def copied(text: str) -> None:
            if text.startswith("romfs "):
                say(0.1 * float(text.split()[1]), "Copying the game's files")

        run([*python, ROOT / "tools/extract.py", args.game, game, "--no-unpack"], log, copied)
        if json.loads((game / "info.json").read_text())["program_id"] not in versions.VERSIONS:
            shutil.rmtree(game)
            raise WrongInput(f"This is another game or another region. {NEEDED}")
    title = json.loads((game / "info.json").read_text())["program_id"]
    say(0.1, "Translating the game's code")
    functions, dispatched = versions.lists(title, gen)
    translate = [*python, "-m", "tools.recomp.gen", game, gen]
    run([*translate, "--extra", functions, "--dispatched", dispatched], log)
    say(0.28, "Translating the game's shaders")
    run([*python, ROOT / "tools/shaders.py", game, gen, args.program], log)
    say(0.3, "Compiling the game's code")
    env = {**os.environ, "ZIG_GLOBAL_CACHE_DIR": str(work / "zig"), "ZIG_LOCAL_CACHE_DIR": str(work / "zig")}
    compile_code(args.cc, gen, data / MODULE, log, env)
    shutil.rmtree(work, ignore_errors=WINDOWS)  # (an antivirus may still be reading a file there)
    (data / "user" / versions.FIRST).mkdir(parents=True, exist_ok=True)  # RecompLauncher writes settings.ini there before a run
    made.write_text(json.dumps(want))
    (data / "ready").write_text(version)
    say(1, "Ready to play")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", type=lambda s: Path(s).absolute())
    ap.add_argument("--again", action="store_true", help="build it even if nothing it depends on has changed")
    ap.add_argument("--data", type=lambda s: Path(s).absolute(), default=data_dir())
    program = ROOT.parents[1] / ("layton-recomp.exe" if WINDOWS else "usr/bin/layton-recomp")
    ap.add_argument("--program", type=lambda s: Path(s).absolute(), default=program)
    ap.add_argument("--cc", type=str.split, help="the C compiler (default: the package's zig)")
    args = ap.parse_args()
    args.cc = args.cc or [str(ROOT.parent / "zig" / ("zig.exe" if WINDOWS else "zig")), "cc", "-target", TARGET]
    (args.data / "logs").mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    with open(args.data / "logs/setup.log", "w", encoding="utf-8") as log:
        try:
            build(args, log)
        except WrongInput as e:
            print(f"wrong-input game {e}", flush=True)
            return 1
        except (Failed, OSError) as e:
            print(f"error: {e}", file=log)
            print(f"The game could not be built.\n{e}\nWhole log: {args.data / 'logs/setup.log'}", flush=True)
            return 1
        print(f"done in {time.monotonic() - start:.0f} s", file=log)
    return 0


if __name__ == "__main__":
    sys.exit(main())
