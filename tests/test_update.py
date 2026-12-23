"""tools/update.py against a server of our own: what it offers, and that nothing damaged is ever installed."""

import hashlib
import io
import json
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

UPDATE = Path(__file__).resolve().parents[1] / "tools/update.py"
NAMES = {"AppImage": "layton-recomp-1.2.0-linux-x86_64.AppImage", "tar.xz": "layton-recomp-1.2.0-linux-x86_64.tar.xz",
         "zip": "layton-recomp-1.2.0-windows-x86_64.zip"}


def packages() -> dict[str, bytes]:
    tar, zipped = io.BytesIO(), io.BytesIO()
    with tarfile.open(fileobj=tar, mode="w:xz") as t:
        info = tarfile.TarInfo("layton-recomp-1.2.0/AppRun")
        info.size, info.mode = 3, 0o755
        t.addfile(info, io.BytesIO(b"new"))
    with zipfile.ZipFile(zipped, "w") as z:
        z.writestr("layton-recomp-1.2.0/layton-recomp.exe", "new")
    return {NAMES["AppImage"]: b"image", NAMES["tar.xz"]: tar.getvalue(), NAMES["zip"]: zipped.getvalue()}


class Update(unittest.TestCase):
    def setUp(self) -> None:
        files, test = packages(), self
        self.damage = False

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self) -> None:
                body = files.get(self.path[1:])
                if self.path == "/releases/latest":
                    base = f"http://127.0.0.1:{self.server.server_port}"
                    assets = [{"name": n, "size": len(b), "digest": "sha256:" + hashlib.sha256(b).hexdigest(),
                               "browser_download_url": f"{base}/{n}"} for n, b in files.items()]
                    body = json.dumps({"tag_name": "v1.2.0", "assets": assets}).encode()
                elif body and test.damage:
                    body = body[:-1] + b"?"
                self.send_response(200 if body else 404)
                self.send_header("Content-Length", str(len(body or b"")))
                self.end_headers()
                self.wfile.write(body or b"")

            def log_message(self, *_: object) -> None:
                pass

        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.api = f"http://127.0.0.1:{server.server_port}"
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name) / "new"

    def run_it(self, *args: object) -> tuple[int, str]:
        r = subprocess.run([sys.executable, UPDATE, *map(str, args)], env={"UPDATE_API": self.api}, capture_output=True, text=True, timeout=60)
        return r.returncode, r.stdout.strip().splitlines()[-1]

    def test_offers_only_a_newer_one(self) -> None:
        self.assertTrue(self.run_it("check", "1.1.9")[1].startswith("update v1.2.0 "))
        for version in ("1.2.0", "1.10.0", "2.0.0"):
            self.assertEqual(self.run_it("check", version), (0, "latest"))

    def test_each_package(self) -> None:
        for kind, program in (("AppImage", ""), ("tar.xz", "AppRun"), ("zip", "layton-recomp.exe")):
            code, last = self.run_it("fetch", "v1.2.0", kind, self.folder)
            self.assertEqual((code, last[:6]), (0, "ready "), kind)
            self.assertIn((Path(last[6:]) / program).read_bytes(), (b"image", b"new"))

    def test_a_damaged_one_is_refused(self) -> None:
        self.damage = True
        for kind in NAMES:
            code, last = self.run_it("fetch", "v1.2.0", kind, self.folder)
            self.assertEqual((code, last[:6]), (1, "error "), kind)

    def test_no_server(self) -> None:
        self.api = "http://127.0.0.1:9"
        code, last = self.run_it("check", "1.0.0")
        self.assertEqual((code, last[:6]), (1, "error "))


if __name__ == "__main__":
    unittest.main()
