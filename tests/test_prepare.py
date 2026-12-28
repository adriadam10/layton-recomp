"""tools/prepare.py refuses a copy that is not the game in words, before it writes anything: RecompLauncher shows them
to the player. No game needed: the headers are made here."""

import io
import json
import lzma
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TITLE = 0x0004000000100600


def cci(title: int, flags: int = 4) -> bytes:
    """A .3ds with one partition: its NCSD header and the partition's NCCH header."""
    head = bytearray(0x4000)
    head[0x100:0x104] = b"NCSD"
    struct.pack_into("<I", head, 0x120, 0x4000 // 0x200)
    part = bytearray(0x200)
    part[0x100:0x104] = b"NCCH"
    struct.pack_into("<Q", part, 0x118, title)
    part[0x18F] = flags
    return bytes(head + part)


class WrongCopy(unittest.TestCase):
    def prepare(self, content: bytes | None) -> tuple[int, str, Path]:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        d = Path(tmp.name)
        cmd = [sys.executable, ROOT / "tools/prepare.py", "--data", d / "data"]
        if content is not None:
            (d / "copy.3ds").write_bytes(content)
            cmd.append(f"--game={d / 'copy.3ds'}")
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
        return r.returncode, r.stdout, d / "data"

    def refused(self, content: bytes | None, words: str) -> None:
        code, out, data = self.prepare(content)
        self.assertEqual(code, 1, out)
        self.assertTrue(out.startswith("wrong-input game "), out)
        self.assertIn(words, out)
        self.assertFalse((data / "ready").exists())

    def test_not_a_game(self):
        self.refused(b"hello" * 200, "not a 3DS game file")

    def test_another_title(self):
        self.refused(cci(0x0004000000030100), "another region")

    def test_encrypted(self):
        self.refused(cci(TITLE, flags=0), "encrypted")

    def test_no_copy_at_all(self):
        self.refused(None, "Choose your copy")


class Memory(unittest.TestCase):
    def test_the_smallest_limit_counts(self):
        sys.path.insert(0, str(ROOT / "tools"))
        import prepare

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "fs"
            (root / "a/b").mkdir(parents=True)
            cgroup = Path(tmp) / "cgroup"
            cgroup.write_text("0::/a/b\n")
            self.assertIsNone(prepare.capped_mib(str(cgroup), str(root)))
            (root / "a/memory.max").write_text(f"{4 << 30}\n")
            (root / "a/b/memory.max").write_text("max\n")
            self.assertEqual(prepare.capped_mib(str(cgroup), str(root)), 4096)
            self.assertIsNone(prepare.capped_mib(str(Path(tmp) / "none"), str(root)))


class Put(unittest.TestCase):
    def test_a_library_in_use_is_moved_away(self):
        sys.path.insert(0, str(ROOT / "tools"))
        import prepare

        with tempfile.TemporaryDirectory() as tmp:
            new, out = Path(tmp) / "new", Path(tmp) / "layton.dll"
            new.write_text("new")
            out.write_text("old")
            replace = Path.replace

            def as_windows(self, to):  # (it refuses while the old one is loaded)
                if to.exists():
                    raise PermissionError(5, "Access is denied")
                return replace(self, to)

            with unittest.mock.patch.object(Path, "replace", as_windows):
                prepare.put(new, out)
            self.assertEqual(out.read_text(), "new")
            self.assertEqual(len(list(Path(tmp).glob("layton.dll.old*"))), 1)
            (Path(tmp) / "new").write_text("newer")
            prepare.put(new, out)
            self.assertEqual([p.name for p in Path(tmp).iterdir()], ["layton.dll"])


class Profile(unittest.TestCase):
    def test_one_the_compiler_cannot_read_is_not_used(self):
        """gcc, a clang older than the package's, a damaged file: the game is made without it, and the log says so."""
        sys.path.insert(0, str(ROOT / "tools"))
        import prepare

        with tempfile.TemporaryDirectory() as tmp:
            trained, log = Path(tmp) / "game.profdata.xz", io.StringIO()
            with unittest.mock.patch.object(prepare, "PROFILE", trained):
                self.assertEqual(prepare.with_profile(["cc"], Path(tmp), dict(os.environ), log), ([], []))
                for content in (b"not even xz", lzma.compress(b"not a profile")):
                    trained.write_bytes(content)
                    self.assertEqual(prepare.with_profile(["cc"], Path(tmp), dict(os.environ), log), ([], []))
            self.assertEqual(log.getvalue().count("profile: not used"), 2)


class Versions(unittest.TestCase):
    def test_the_lists_of_a_moved_version(self):
        sys.path.insert(0, str(ROOT / "tools"))
        import versions

        with tempfile.TemporaryDirectory() as tmp:
            read = lambda title: [
                [int(w, 16) for w in p.read_text().split()] for p in versions.lists(title, Path(tmp))
            ]
            first, dutch, american = (read(f"0004000000100{n}00") for n in (6, 5, 7))
        self.assertEqual(first, dutch)
        moved = lambda a: a + 4 if 0x2DA8C4 <= a < 0x3134D8 else a
        self.assertEqual([[moved(a) for a in names] for names in first], american)
        self.assertIn(0x2EE430, american[1])  # the end of a group of draws
        self.assertIn(0x20B08C, american[1])  # drawing: before the stretch


class Manifest(unittest.TestCase):
    def test_same_title_and_paths(self):
        sys.path.insert(0, str(ROOT / "tools"))
        import versions

        m = json.loads((ROOT / "packaging/recomplauncher.json").read_text())
        self.assertEqual(m["inputs"][0]["check"]["ids"], list(versions.VERSIONS))
        self.assertTrue(all(any(f"/{t}/" in p for t in versions.VERSIONS) for p in m["saves"]))


if __name__ == "__main__":
    unittest.main()
