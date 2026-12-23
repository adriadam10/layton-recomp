#!/usr/bin/env python3
"""The network side of the program's own update: is there a newer release on GitHub, and its package, checked and unpacked.

Why in Python: the program has no HTTP, and the package already carries this Python for tools/prepare.py. runtime/update.cpp
runs it, reads its lines and swaps the files once this has ended (Windows cannot rename a folder whose program is running).
Nothing else in the program uses the internet, and nothing is sent but the request for the latest published release.

Usage: update.py check VERSION          "update TAG BYTES" if the latest release is newer, else "latest"
       update.py fetch TAG KIND FOLDER  "progress <0-1>", then "ready PATH": the AppImage, or the package's unpacked folder
KIND: AppImage, tar.xz or zip. Any failure: "error <why>" and exit code 1.
UPDATE_API=http://127.0.0.1:PORT asks another server instead of GitHub (tests/test_update.py, tools/update_try.sh)."""

import hashlib
import http.client
import json
import os
import re
import shutil
import ssl
import sys
import tarfile
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

API = os.environ.get("UPDATE_API") or "https://api.github.com/repos/adriadam10/layton-recomp"
SUFFIX = {"AppImage": "-linux-x86_64.AppImage", "tar.xz": "-linux-x86_64.tar.xz", "zip": "-windows-x86_64.zip"}
# where distributions keep their certificates, for a Python that does not find them by itself
CERTIFICATES = ("/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem")


def say(*words: object) -> None:
    print(*words, flush=True)


def get(url: str, timeout: int):
    context = ssl.create_default_context()
    if not context.cert_store_stats()["x509_ca"]:
        for path in CERTIFICATES:
            if Path(path).is_file():
                context.load_verify_locations(cafile=path)
                break
    headers = {"User-Agent": "layton-recomp", "Accept": "application/vnd.github+json"}
    if url.startswith(API):
        return urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=timeout, context=context)
    return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "layton-recomp"}), timeout=timeout, context=context)


def number(version: str) -> tuple[int, ...]:
    m = re.match(r"v?(\d+)\.(\d+)\.(\d+)$", version)
    if not m:
        raise ValueError(f"{version} is not a version")
    return tuple(int(x) for x in m.groups())


def latest() -> dict:
    with get(f"{API}/releases/latest", 5) as r:  # (never a draft or a pre-release)
        return json.load(r)


def check(version: str) -> None:
    release = latest()
    if number(release["tag_name"]) <= number(version):
        return say("latest")
    say("update", release["tag_name"], max((a["size"] for a in release["assets"]), default=0))


def unpack(package: Path, folder: Path) -> Path:
    """The one folder inside a package."""
    if package.suffix == ".zip":
        with zipfile.ZipFile(package) as z:
            z.extractall(folder)
    else:
        with tarfile.open(package) as t:
            t.extractall(folder, filter="tar")
    package.unlink()
    (top,) = folder.iterdir()
    return top


def fetch(tag: str, kind: str, folder: Path) -> None:
    release = latest()
    if release["tag_name"] != tag:
        raise ValueError(f"the latest release is now {release['tag_name']}")
    asset = next((a for a in release["assets"] if a["name"].endswith(SUFFIX[kind])), None)
    if not asset:
        raise ValueError(f"{tag} has no {kind} package")
    kind_, _, want = (asset.get("digest") or "").partition(":")
    if kind_ != "sha256" or not want:
        raise ValueError(f"GitHub gives no sha256 for {asset['name']}")
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True, exist_ok=True)
    package, size = folder / asset["name"], int(asset["size"])
    if shutil.disk_usage(folder).free < size * 6:  # (a package unpacks to some four times its size)
        raise ValueError(f"not enough free space in {folder}")
    done, shown, h = 0, -1, hashlib.sha256()
    with get(asset["browser_download_url"], 30) as r, open(package, "wb") as f:
        while piece := r.read(1 << 18):
            f.write(piece)
            h.update(piece)
            done += len(piece)
            if shown != (shown := done * 100 // max(size, 1)):
                say(f"progress {shown / 100:.2f}")
    if done != size or h.hexdigest() != want:
        raise ValueError(f"{asset['name']} came damaged: try again")
    if kind == "AppImage":
        package.chmod(0o755)
        return say("ready", package)
    say("ready", unpack(package, folder))


def main() -> int:
    try:
        match sys.argv[1:]:
            case ["check", version]:
                check(version)
            case ["fetch", tag, kind, folder]:
                fetch(tag, kind, Path(folder).absolute())
            case _:
                sys.exit(__doc__)
    except (OSError, ValueError, KeyError, http.client.HTTPException, tarfile.TarError, zipfile.BadZipFile) as e:
        why = e.reason if isinstance(e, urllib.error.URLError) else e
        say("error", str(why).replace("\n", " ") or type(e).__name__)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
