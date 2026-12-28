#!/usr/bin/env python3
"""Train the game's profile: which functions and branches run, so that each player's set-up compiles the game for them.

Why: the translated code is large and most of it never runs, and what runs is spread over all of it: the processor waits for its
instruction cache. The profile holds names and counts, nothing of the game's code, so it goes in git and in the package
(tools/game.profdata.xz), and tools/prepare.py uses it on Linux and Windows alike. Without that file, everything is as before.

It sets the game up with the zig of the package, compiled to count, plays a new game to the first puzzle (tools/live.sh) and
puts the counts together with LLVM's own tools, which zig does not bring: fetched by sha256 from conda-forge. They have to be of
zig's LLVM: a newer one writes a profile that the player's zig cannot read.

After a change of the translator, a function whose code is another loses its counts and nothing else: train it again now and then.

Usage: python3 tools/pgo.py COPY [--folder FOLDER]    on Linux, with build/layton-recomp made
       COPY: the game (.3ds, .cci, .cxi, .cia); FOLDER: what it makes on the way (scratchpad/pgo; the downloads stay)"""

import argparse
import lzma
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

import package
import prepare

LLVM = "https://conda.anaconda.org/conda-forge/"
PINS = {
    "llvm-tools": (
        LLVM + "linux-64/llvm-tools-22-22.1.8-hff5219a_4.conda",
        "c5d1145a6940bb0de919b39beb2efded3f09663928bdcc20b6a503656390946b",
    ),
    "libllvm": (
        LLVM + "linux-64/libllvm22-22.1.8-h1f54d52_4.conda",
        "766cd4b73adb9370c086a084bc11e6d0f52a5aa05df489d6f93810e24f0470d9",
    ),
    "compiler-rt": (
        LLVM + "noarch/compiler-rt22_linux-64-22.1.8-h0e38de2_2.conda",
        "904e27f8b3b546bea397e2c68d5c82c6f0a24dbe24def9a7dee714e0b679c586",
    ),
}

# The counts written every few seconds: the program ends without running what is left for the end (rt_exit), LLVM's own way
WRITER = """#include <pthread.h>
#include <unistd.h>
void __llvm_profile_initialize_file(void);
int __llvm_profile_write_file(void);
const char *__llvm_profile_get_filename(void);
// (it writes after what the file has: without the unlink, every copy of the counts would stay in it)
static void *counts(void *unused) { for (;;) sleep(3), unlink(__llvm_profile_get_filename()), __llvm_profile_write_file(); }
__attribute__((constructor)) static void start(void) {
    pthread_t thread;
    __llvm_profile_initialize_file();
    pthread_create(&thread, 0, counts, 0);
}
"""


def tool(name: str, downloads: Path) -> Path:
    """A conda-forge package's files, unpacked once."""
    to = downloads / PINS[name][0].rsplit("/", 1)[1].removesuffix(".conda")
    if not to.exists():
        with tempfile.TemporaryDirectory(dir=downloads) as tmp:
            with zipfile.ZipFile(package.fetch(name, downloads)) as z:
                inner = next(n for n in z.namelist() if n.startswith("pkg-"))
                z.extract(inner, tmp)
            with tarfile.open(Path(tmp) / inner) as t:
                t.extractall(Path(tmp) / "out", filter="tar")
            (Path(tmp) / "out").rename(to)
    return to


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("copy", type=Path)
    ap.add_argument("--folder", type=lambda s: Path(s).absolute(), default=package.ROOT / "scratchpad/pgo")
    args = ap.parse_args()
    downloads, data = args.folder / "downloads", args.folder / "count"
    downloads.mkdir(parents=True, exist_ok=True)
    package.PINS.update(PINS)
    if not (zig := downloads / "zig").exists():
        package.unpack(package.fetch("zig", downloads), zig)
    counts = next(tool("compiler-rt", downloads).rglob("libclang_rt.profile-x86_64.a"))
    merge, lib = tool("llvm-tools", downloads) / "bin/llvm-profdata-22", tool("libllvm", downloads) / "lib"

    # the same set-up as a player's, with the code compiled to count
    writer = args.folder / "writer.c"
    writer.write_text(WRITER)
    cc = [str(zig / "zig"), "cc", "-target", prepare.TARGET]
    prepare.with_profile = lambda *_: (["-fprofile-instr-generate"], [writer, counts])
    program = package.ROOT / "build/layton-recomp"
    sys.argv = ["prepare.py", "--again", f"--game={args.copy.resolve()}", f"--data={data}", f"--program={program}", f"--cc={' '.join(cc)}"]
    if prepare.main():
        raise SystemExit("the game that counts was not made")

    for old in args.folder.glob("*.profraw"):
        old.unlink()
    live, name = package.ROOT / "tools/live.sh", "pgo"
    env = {**os.environ, "DATA": str(data), "SPEED": "400", "PROFILE": f"{args.folder}/%p.profraw"}
    subprocess.run([live, "start", name], env=env, check=True)
    try:
        orders = ";".join((package.ROOT / "tools/orders/puzzle1.txt").read_text().splitlines())
        subprocess.run([live, "do", name, f"{orders};WAIT 600"], env=env, check=True)
    finally:
        subprocess.run([live, "stop", name], env=env, check=False)
    raws = sorted(args.folder.glob("*.profraw"))
    if not raws:
        raise SystemExit("no counts were written")
    env = {**os.environ, "LD_LIBRARY_PATH": str(lib)}
    subprocess.run([merge, "merge", "--sparse", "-o", args.folder / "game.profdata", *raws], env=env, check=True)
    subprocess.run([merge, "show", "--topn=5", args.folder / "game.profdata"], env=env, check=True)
    prepare.PROFILE.write_bytes(lzma.compress((args.folder / "game.profdata").read_bytes(), preset=9))
    shutil.rmtree(data)
    print(f"{prepare.PROFILE.relative_to(package.ROOT)}: {prepare.PROFILE.stat().st_size} bytes; look at scratchpad/run/{name}/last.png")


if __name__ == "__main__":
    main()
