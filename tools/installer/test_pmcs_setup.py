"""Run with python tools/installer/test_pmcs_setup.py."""
import hashlib
import json
from pathlib import Path
import tempfile
import shutil
import uuid
import unittest
from unittest.mock import patch
import pmcs_setup

from pmcs_setup import EXE, install, prepare, validate


class LoadiineCase(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.gettempdir()) / ("pmcs-test-" + uuid.uuid4().hex)
        self.root.mkdir()
        self.addCleanup(shutil.rmtree, self.root)
        for folder in ("code", "content", "meta"):
            (self.root / folder).mkdir()
        (self.root / "content/file").touch()
        (self.root / "code/main.rpx").write_bytes(b"fixture")
        self.digest = hashlib.sha256(b"fixture").hexdigest()
        self.metadata("000500001F600B00")

    def metadata(self, tid):
        (self.root / "meta/meta.xml").write_text(f"<menu><title_id>{tid}</title_id></menu>")


class LoadiineTests(LoadiineCase):
    def test_loadiine_paths(self):
        for tid in ("000500001F600B00", "00050000101F6000", "00050000101F5F00"):
            self.metadata(tid.lower())
            for path in (self.root, self.root / "code", self.root / "code/main.rpx"):
                self.assertEqual(validate(path, self.digest), (self.root.resolve(), tid))

    def test_wrong_game(self):
        self.metadata("0005000010143500")
        with self.assertRaises(ValueError):
            validate(self.root, self.digest)

    def test_inconsistent_metadata(self):
        (self.root / "code/app.xml").write_text("<app><title_id>00050000101F6000</title_id></app>")
        with self.assertRaises(ValueError):
            validate(self.root, self.digest)

    def test_wrong_executable(self):
        with self.assertRaises(ValueError):
            validate(self.root, "0" * 64)

    def test_incomplete(self):
        for name in ("code/main.rpx", "meta", "content"):
            part = self.root / name
            hidden = part.rename(self.root / "hidden")
            with self.assertRaises(ValueError):
                validate(self.root, self.digest)
            hidden.rename(part)


class PrepareTests(LoadiineCase):
    """The setup without a window (recomplauncher.json)."""

    def setUp(self):
        super().setUp()
        self.pkg, self.data = self.root / "release", self.root / "data"
        package = self.pkg / "sdk/pmcs"
        (package / "bin").mkdir(parents=True)
        (package / EXE).write_bytes(b"runtime")
        (package / "bin/pmcs-v1.exe").write_bytes(b"older")
        (package / "bin/portable.txt").write_text("portable")
        (package / "rpx.sha256").write_text(self.digest)
        (self.pkg / "sdk/manifest.json").write_text(json.dumps(dict(version="v1")))
        self.lines = []
        if pmcs_setup.LINUX:
            # Exercise the install protocol with a synthetic dump, without translating it.
            def build_guest(pkg, data, game, say, rebuild):
                if rebuild:
                    (data / "bin/libpmcs-guest.so").write_bytes(b"fixture")
            compiler = patch("pmcs_linux.build_guest", side_effect=build_guest)
            self.compiler = compiler.start()
            self.addCleanup(compiler.stop)

    @unittest.skipUnless(pmcs_setup.LINUX, "Linux native guest")
    def test_guest_recovery(self):
        self.assertEqual(self.prepare(), 0)
        guest = self.data / "bin/libpmcs-guest.so"
        guest.unlink()
        self.compiler.side_effect = ValueError("build failed")
        self.assertEqual(self.prepare(), 1)
        self.assertFalse((self.data / "install.json").exists())

    def prepare(self, game=None):
        self.lines.clear()
        return prepare(self.pkg, self.data, game or self.root, self.lines.append)

    def test_prepare(self):
        self.assertEqual(self.prepare(), 0)
        self.assertEqual(self.lines[-1], "progress 1 Ready to play")
        self.assertTrue((self.data / EXE).is_file())
        self.assertFalse((self.data / "bin/pmcs-v1.exe").exists())
        before = (self.data / "install.json").read_text()
        self.assertEqual(self.prepare(), 0)
        self.assertEqual(self.lines[-1], "progress 1 Already set up")
        # the setup window writes the same
        install(self.pkg / "sdk/pmcs", self.data, self.root.resolve(), "000500001F600B00", "v1")
        self.assertEqual((self.data / "install.json").read_text(), before)

    def test_new_release(self):
        self.prepare()
        (self.data / "save").mkdir()
        (self.data / "save/data00.bin").write_bytes(b"save")
        (self.pkg / "sdk/pmcs" / EXE).write_bytes(b"newer runtime")
        self.assertEqual(self.prepare(), 0)
        self.assertEqual(self.lines[-1], "progress 1 Ready to play")
        self.assertEqual((self.data / EXE).read_bytes(), b"newer runtime")
        self.assertEqual((self.data / "save/data00.bin").read_bytes(), b"save")

    def test_stopped_setup(self):
        self.prepare()
        (self.data / "install.json").unlink()
        leftover = self.data / "bin" / (uuid.uuid4().hex + ".tmp")
        leftover.write_bytes(b"half")
        (self.data / "bin/notes.tmp").write_bytes(b"not ours")
        self.assertEqual(self.prepare(), 0)
        self.assertFalse(leftover.exists())
        self.assertTrue((self.data / "bin/notes.tmp").exists())
        self.assertTrue((self.data / "install.json").is_file())

    def test_wrong_copy(self):
        (self.root / "code/main.rpx").write_bytes(b"another region")
        self.assertNotEqual(self.prepare(), 0)
        self.assertTrue(self.lines[-1].startswith("wrong-input game "))
        self.assertNotEqual(self.prepare(self.root / "nothing"), 0)
        self.assertTrue(self.lines[-1].startswith("wrong-input game "))
        self.assertFalse((self.data / "install.json").exists())


if __name__ == "__main__":
    unittest.main()
