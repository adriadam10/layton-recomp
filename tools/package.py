#!/usr/bin/env python3
"""Make the release files of a built program: one folder, packed as a .tar.xz and as an AppImage, or as a .zip for Windows.

Why one folder both ways: RecompLauncher unpacks an AppImage and plays from its folder, so the two have to run alike.
The player has no compiler, so setup/ carries Python and zig (pinned by sha256) and the sources that tools/prepare.py
needs. Nothing of the game goes in: check_no_game() stops on it.

Usage: python3 tools/package.py PROGRAM VERSION OUT [--system linux|windows] [--downloads DIR]
Layout: AppRun, recomplauncher.json, licences/, usr/bin/layton-recomp, setup/{VERSION,python,zig,recomp-update,src}; on Windows, layton-recomp.exe at the
top and its import library in setup/. packaging/build.sh runs this, with LLVM_MINGW set for Windows."""

import argparse
import hashlib
import os
import shutil
import subprocess
import tarfile
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PBS = "https://github.com/astral-sh/python-build-standalone/releases/download/20261026/"
UPDATE = "https://github.com/adriadam10/recomp-update/releases/download/v0.1.0/"  # runtime/update.cpp runs it
PINS = {
    "python": (
        PBS + "cpython-3.14.10%2B20261026-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz",
        "4d3c16c59ed0802a3d1d34d8bce504b15ceeaff39d62dadecc6a9fa803412aed",
    ),
    "zig": (
        "https://ziglang.org/download/0.17.1/zig-x86_64-linux-0.17.1.tar.xz",
        "3581863e3cbcfd0fce0efc682ce7e9e93da96668a977791d356a26d2a7e9b17a",
    ),
    "python-windows": (
        PBS + "cpython-3.14.10%2B20261026-x86_64-pc-windows-msvc-install_only_stripped.tar.gz",
        "c1876a9795d3a94ee49a1499a69cd91e26ca3e2829593f93fa6e4db90d05402b",
    ),
    "zig-windows": (
        "https://ziglang.org/download/0.17.1/zig-x86_64-windows-0.17.1.zip",
        "b03f477a1943673e02aca0f570e8030dffd536ce1f45cbc4d3326ec31159562e",
    ),
    "recomp-update": (UPDATE + "recomp-update-linux-x86_64", "d8ff15d2ec95f17834e3d64c6c77b9fd124508e4f61223c83b6585b8e4192a1d"),
    "recomp-update-windows": (
        UPDATE + "recomp-update-windows-x86_64.exe",
        "e0d64858aee314fb5d5a409f68646fdddfd2186f2455ab6c5812e6e0836690fe",
    ),
    "recomp-update-licences": (UPDATE + "recomp-update-licences.txt", "7f4f984af52fa636146b7d361ca1b791a4cc7f31440635fc2c130c864c557a1c"),
    "appimagetool": (
        "https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage",
        "ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0",
    ),
    "runtime": (
        "https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64",
        "2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d",
    ),
}
SOURCES = ["tools/prepare.py", "tools/versions.py", "tools/extract.py", "tools/ctrcrypto.py", "tools/shaders.py", "tools/census/l5.py"]
SOURCES += ["tools/game.profdata.xz", "tools/recomp/*.py", "games/*.txt", "games/*/*.txt", "runtime/cpu.h"]
# what asks for its whole text in the package (packaging/THIRD_PARTY_NOTICES.txt), in third_party/recomp-menu
LICENCES = {"recomp-menu.txt": "LICENSE", "imgui.txt": "third_party/imgui/LICENSE.txt", "Nunito.txt": "fonts/LICENSE-Nunito.txt"}
# zig's parts for other systems, and Python's that nothing here imports
ZIG_DROP = ["doc", "lib/docs", "lib/build-web", "lib/init", "lib/libcxx", "lib/libcxxabi", "lib/libtsan"]
ZIG_DROP += [f"lib/libc/{x}" for x in ("darwin", "freebsd", "netbsd", "openbsd", "musl", "wasi")]
PYTHON_UNUSED = ("idlelib", "tkinter", "ensurepip", "site-packages", "turtledemo", "test")
DROP = {
    "linux": (
        [*ZIG_DROP, "lib/libc/mingw"],
        ["include", "share", "lib/tcl*", "lib/tk*", "lib/itcl*", "lib/thread*", "lib/pkgconfig"]
        + [f"lib/python3.14/{x}" for x in (*PYTHON_UNUSED, "config-*")],
    ),
    "windows": (
        [*ZIG_DROP, "lib/libc/glibc"],
        ["include", "libs", "tcl", "Scripts", "DLLs/tcl*", "DLLs/tk*", "DLLs/_tkinter*"] + [f"Lib/{x}" for x in PYTHON_UNUSED],
    ),
}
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
    # recomp-update's files have the same name in every version: each version in a folder of its own
    path = into / (url.split("/download/")[1] if url.startswith(UPDATE) else url.rsplit("/", 1)[1].replace("%2B", "+"))
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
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
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as z:
            top = z.namelist()[0].split("/")[0]
            z.extractall(to.parent)
        (to.parent / top).rename(to)
        return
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
        bad |= p.name in ("romfs.bin", "code.bin", "exheader.bin", "layton.so", "layton.dll", "table.c", "shaders.c")
        if bad or p.is_file() and p.suffix == ".c" and "zig/lib" not in str(p):
            raise SystemExit(f"{p} looks like part of the game: it cannot go in a package")


def finish_linux(app: Path, downloads: Path) -> list[Path]:
    (app / "AppRun").write_text(APPRUN)
    (app / "AppRun").chmod(0o755)
    (app / "layton-recomp.desktop").write_text(DESKTOP)
    shutil.copy2(ROOT / "packaging/icon.svg", app / "layton-recomp.svg")
    (app / ".DirIcon").symlink_to("layton-recomp.svg")
    check_no_game(app)
    tarball, image = (app.parent / f"{app.name}.{x}" for x in ("tar.xz", "AppImage"))
    subprocess.run(["tar", "-C", app.parent, "-I", "xz -T0 -6", "-cf", tarball, app.name], check=True)
    tool = fetch("appimagetool", downloads)
    tool.chmod(0o755)
    env = {**os.environ, "ARCH": "x86_64", "APPIMAGE_EXTRACT_AND_RUN": "1"}  # an AppImage itself: no FUSE in a container
    cmd = [tool, "--no-appstream", "--runtime-file", fetch("runtime", downloads), app, image]
    subprocess.run(cmd, env=env, check=True)
    return [tarball, image]


def finish_windows(app: Path, imports: Path) -> list[Path]:
    shutil.copy2(imports, app / "setup")
    check_no_game(app)
    return [Path(shutil.make_archive(str(app), "zip", app.parent, app.name))]


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("program", type=Path)
    ap.add_argument("version", help="like 0.1.0")
    ap.add_argument("out", type=Path)
    ap.add_argument("--system", choices=DROP, default="linux")
    ap.add_argument("--downloads", type=Path, default=ROOT / "build/downloads")
    a = ap.parse_args()
    windows = a.system == "windows"
    app = a.out.resolve() / f"layton-recomp-{a.version}-{a.system}-x86_64"
    shutil.rmtree(app, ignore_errors=True)
    program = app / ("layton-recomp.exe" if windows else "usr/bin/layton-recomp")
    program.parent.mkdir(parents=True)
    (app / "setup").mkdir()
    (app / "setup/VERSION").write_text(a.version.removeprefix("v") + "\n")
    strip = f"{os.environ['LLVM_MINGW']}/bin/llvm-strip" if windows else "strip"
    subprocess.run([strip, "-o", program, a.program], check=True)
    for tool, unused in zip(("zig", "python"), DROP[a.system], strict=True):
        unpack(fetch(tool + "-windows" * windows, a.downloads), app / "setup" / tool)
        drop(app / "setup" / tool, unused)
    update = app / "setup" / ("recomp-update.exe" if windows else "recomp-update")
    shutil.copy2(fetch("recomp-update" + "-windows" * windows, a.downloads), update)
    update.chmod(0o755)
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
    (app / "licences").mkdir()
    for name, p in LICENCES.items():
        shutil.copy2(ROOT / "third_party/recomp-menu" / p, app / "licences" / name)
    shutil.copy2(fetch("recomp-update-licences", a.downloads), app / "licences/recomp-update.txt")
    made = finish_windows(app, a.program.parent / "liblayton-recomp.dll.a") if windows else finish_linux(app, a.downloads)
    for p in made:
        print(f"{p.name}: {p.stat().st_size >> 20} MB")


if __name__ == "__main__":
    main()
