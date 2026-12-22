#!/usr/bin/env python3
"""Make the release files of a built program: one folder, packed as a .tar.xz and as an AppImage.

Why one folder both ways: RecompLauncher unpacks an AppImage and plays from its folder, so the two have to run alike.
The player has no compiler, so setup/ carries Python and zig (pinned by sha256) and the sources that tools/prepare.py
needs. Nothing of the game goes in: check_no_game() stops on it.

Usage: python3 tools/package.py PROGRAM VERSION OUT [--downloads DIR]
Layout: AppRun, recomplauncher.json, usr/bin/layton-recomp, setup/{python,zig,src}. packaging/build.sh runs this."""

import argparse
import hashlib
import os
import shutil
import subprocess
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PBS = "https://github.com/astral-sh/python-build-standalone/releases/download/20261026/"
PINS = {
    "python": (
        PBS + "cpython-3.14.10%2B20261026-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz",
        "4d3c16c59ed0802a3d1d34d8bce504b15ceeaff39d62dadecc6a9fa803412aed",
    ),
    "zig": (
        "https://ziglang.org/download/0.17.1/zig-x86_64-linux-0.17.1.tar.xz",
        "3581863e3cbcfd0fce0efc682ce7e9e93da96668a977791d356a26d2a7e9b17a",
    ),
    "appimagetool": (
        "https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage",
        "ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0",
    ),
    "runtime": (
        "https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64",
        "2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d",
    ),
}
SOURCES = ["tools/prepare.py", "tools/extract.py", "tools/ctrcrypto.py", "tools/shaders.py", "tools/census/l5.py"]
SOURCES += ["tools/recomp/*.py", "games/*/*.txt", "runtime/cpu.h"]
# zig's parts for other systems, and Python's that nothing here imports
ZIG_DROP = ["doc", "lib/docs", "lib/build-web", "lib/init", "lib/libcxx", "lib/libcxxabi", "lib/libtsan"]
ZIG_DROP += [f"lib/libc/{x}" for x in ("darwin", "freebsd", "netbsd", "openbsd", "mingw", "musl", "wasi")]
PYTHON_DROP = ["include", "share", "lib/tcl*", "lib/tk*", "lib/itcl*", "lib/thread*", "lib/pkgconfig"]
PYTHON_DROP += [f"lib/python3.14/{x}" for x in ("idlelib", "tkinter", "ensurepip", "site-packages", "turtledemo", "test")]
PYTHON_DROP += ["lib/python3.14/config-*"]
APPRUN = '#!/bin/sh\nexec "$(dirname "$(readlink -f "$0")")/usr/bin/layton-recomp" "$@"\n'
DESKTOP = """[Desktop Entry]
Type=Application
Name=layton-recomp
Comment=Professor Layton vs. Phoenix Wright, recompiled for PC
Exec=layton-recomp
Icon=layton-recomp
Categories=Game;
Terminal=false
"""


def fetch(name: str, into: Path) -> Path:
    url, sha = PINS[name]
    path = into / url.rsplit("/", 1)[1].replace("%2B", "+")
    if not path.exists():
        into.mkdir(parents=True, exist_ok=True)
        part = path.with_name(path.name + ".part")
        with urllib.request.urlopen(url, timeout=120) as r, open(part, "wb") as f:
            shutil.copyfileobj(r, f)
        part.replace(path)
    with open(path, "rb") as f:
        got = hashlib.file_digest(f, "sha256").hexdigest() if hasattr(hashlib, "file_digest") else sha256(f)
    if got != sha:
        path.unlink()
        raise SystemExit(f"{url}: sha256 {got}, expected {sha}")
    return path


def sha256(f) -> str:  # Python 3.10 (Ubuntu 22.04) has no hashlib.file_digest
    h = hashlib.sha256()
    while piece := f.read(1 << 20):
        h.update(piece)
    return h.hexdigest()


def unpack(archive: Path, to: Path) -> None:
    """An archive's one top folder, as TO."""
    with tarfile.open(archive) as t:
        top = t.next().name.split("/")[0]
    with tarfile.open(archive) as t:
        t.extractall(to.parent)
    (to.parent / top).rename(to)


def drop(folder: Path, patterns: list[str]) -> None:
    for pattern in patterns:
        for p in folder.glob(pattern):
            shutil.rmtree(p) if p.is_dir() else p.unlink()


def check_no_game(app: Path) -> None:
    for p in app.rglob("*"):
        bad = p.suffix in (".3ds", ".cci", ".cxi", ".cia", ".shdc", ".fa", ".moflex", ".vert", ".spv")
        bad |= p.name in ("romfs.bin", "code.bin", "exheader.bin", "layton.so", "table.c", "shaders.c")
        if bad or p.is_file() and p.suffix == ".c" and "zig/lib" not in str(p):
            raise SystemExit(f"{p} looks like part of the game: it cannot go in a package")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("program", type=Path)
    ap.add_argument("version", help="like 0.1.0")
    ap.add_argument("out", type=Path)
    ap.add_argument("--downloads", type=Path, default=ROOT / "build/downloads")
    a = ap.parse_args()
    name = f"layton-recomp-{a.version}-linux-x86_64"
    app = a.out.resolve() / name
    shutil.rmtree(app, ignore_errors=True)
    (app / "usr/bin").mkdir(parents=True)
    (app / "setup").mkdir()
    subprocess.run(["strip", "-o", app / "usr/bin/layton-recomp", a.program], check=True)
    unpack(fetch("python", a.downloads), app / "setup/python")
    drop(app / "setup/python", PYTHON_DROP)
    unpack(fetch("zig", a.downloads), app / "setup/zig")
    drop(app / "setup/zig", ZIG_DROP)
    for pattern in SOURCES:
        found = sorted(ROOT.glob(pattern))
        if not found:
            raise SystemExit(f"no {pattern}")
        for p in found:
            to = app / "setup/src" / p.relative_to(ROOT)
            to.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, to)
    for p in ("LICENSE", "packaging/THIRD_PARTY_NOTICES.txt", "packaging/recomplauncher.json"):
        shutil.copy2(ROOT / p, app)
    (app / "AppRun").write_text(APPRUN)
    (app / "AppRun").chmod(0o755)
    (app / "layton-recomp.desktop").write_text(DESKTOP)
    shutil.copy2(ROOT / "packaging/icon.svg", app / "layton-recomp.svg")
    (app / ".DirIcon").symlink_to("layton-recomp.svg")
    check_no_game(app)

    subprocess.run(["tar", "-C", app.parent, "-I", "xz -T0 -6", "-cf", app.parent / f"{name}.tar.xz", name], check=True)
    tool = fetch("appimagetool", a.downloads)
    tool.chmod(0o755)
    env = {**os.environ, "ARCH": "x86_64", "APPIMAGE_EXTRACT_AND_RUN": "1"}  # an AppImage itself: no FUSE in a container
    image = app.parent / f"{name}.AppImage"
    cmd = [tool, "--no-appstream", "--runtime-file", fetch("runtime", a.downloads), app, image]
    subprocess.run(cmd, env=env, check=True)
    for p in (app.parent / f"{name}.tar.xz", image):
        print(f"{p.name}: {p.stat().st_size >> 20} MB")


if __name__ == "__main__":
    main()
