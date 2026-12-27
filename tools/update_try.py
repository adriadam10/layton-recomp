#!/usr/bin/env python3
"""Try the program's own update from end to end on Linux: an older package takes a newer one from a server of our own,
restarts as it, builds the game again and plays, with the save as it was. Why: the update can otherwise be tried only once
a release is out, and a broken one leaves its players without the next.

Usage: tools/update_try.py OLD NEW DATA FOLDER   (hidden and silent; exit code 0 if all went well)
       tools/update_try.py --serve NEW [PORT]    only the server, for a program elsewhere: RECOMP_UPDATE_API=http://HOST:PORT
                                                 (UPDATE_API too, for one before 1.3.0)
OLD, NEW: two AppImages, or two .tar.xz, of tools/package.py. DATA: a folder set up by any version, copied. FOLDER: for the
try, emptied. The program takes the offer by itself with RECOMP_UPDATE=1 (runtime/update.cpp)."""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


def serve(package: Path, port: int = 0) -> ThreadingHTTPServer:
    """GitHub's answer for the latest release, with one package in it, and the package."""
    version = re.search(r"-(\d+\.\d+\.\d+)-", package.name)[1]
    digest = hashlib.sha256(package.read_bytes()).hexdigest()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self) -> None:
            url = f"http://{self.headers['Host']}/{package.name}"
            asset = {"name": package.name, "size": package.stat().st_size, "digest": f"sha256:{digest}", "browser_download_url": url}
            body = json.dumps({"tag_name": f"v{version}", "assets": [asset]}).encode()
            if self.path == f"/{package.name}":
                body = package.read_bytes()
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    return ThreadingHTTPServer(("127.0.0.1", port), Handler)


def main() -> int:
    if len(sys.argv) in (3, 4) and sys.argv[1] == "--serve":
        server = serve(Path(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) == 4 else 8765)
        print(f"http://127.0.0.1:{server.server_port}", flush=True)
        server.serve_forever()
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    old, new, data, folder = (Path(a).absolute() for a in sys.argv[1:])
    server = serve(new)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    shutil.rmtree(folder, ignore_errors=True)
    (folder / "home").mkdir(parents=True)
    subprocess.run(["cp", "-a", "--reflink=auto", data, folder / "data"], check=True)
    save = folder / "data/user/0004000000100600/savedata/kept"  # (not the game's: only to see that the folder is left alone)
    save.parent.mkdir(parents=True, exist_ok=True)
    save.write_text("kept")
    if old.name.endswith(".AppImage"):
        program = Path(shutil.copy2(old, folder / "layton-recomp.AppImage"))
    else:
        (folder / "app").mkdir()
        subprocess.run(["tar", "-xf", old, "-C", folder / "app", "--strip-components=1"], check=True)
        program = folder / "app/AppRun"
        (folder / "app/mine.txt").write_text("the player's")
    env = {"PATH": "/usr/bin:/bin", "HOME": str(folder / "home"), "SDL_VIDEO_DRIVER": "offscreen", "SDL_AUDIO_DRIVER": "dummy",
           "RECOMP_UPDATE_API": f"http://127.0.0.1:{server.server_port}", "RECOMP_UPDATE": "1"}
    env["UPDATE_API"] = env["RECOMP_UPDATE_API"]  # (what a program before 1.3.0 reads)
    if "XDG_RUNTIME_DIR" in os.environ:
        env["XDG_RUNTIME_DIR"] = os.environ["XDG_RUNTIME_DIR"]
    want = re.search(r"-(\d+\.\d+\.\d+)-", new.name)[1]
    ready, log = folder / "data/ready", folder / "data/logs/layton.log"
    start = time.monotonic()
    with open(folder / "run.log", "w") as out:
        game = subprocess.Popen([program, "--data", folder / "data"], env=env, stdout=out, stderr=out, start_new_session=True)
    try:
        while time.monotonic() - start < 900:
            time.sleep(1)
            built = ready.exists() and ready.read_text().strip() == want
            if built and "native renderer" in log.read_text(errors="replace") and "update: latest" in log.read_text(errors="replace"):
                break
            if game.poll() is not None:
                print(f"the program ended with {game.returncode}")
                break
        time.sleep(5)  # (it goes on playing)
        checks = {
            "the game was built by the new version": ready.exists() and ready.read_text().strip() == want,
            "it plays": game.poll() is None and "native renderer" in log.read_text(errors="replace"),
            "the save is there": save.exists(),
            "and a copy of it": any((folder / "data/user/0004000000100600/backups").glob("*before update*")),
            "no download is left": not list(folder.glob(".layton-recomp-update")) and not (folder / "app/update").exists(),
        }
        if program.name == "AppRun":
            checks["a file of the player's is left alone"] = (folder / "app/mine.txt").exists()
    finally:
        if game.poll() is None:
            os.killpg(game.pid, 15)
    for what, ok in checks.items():
        print("ok " if ok else "NO ", what)
    print(f"{time.monotonic() - start:.0f} s; {folder / 'run.log'}")
    return 0 if all(checks.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
