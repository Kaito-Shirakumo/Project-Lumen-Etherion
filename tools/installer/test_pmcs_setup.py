"""Run with python tools/installer/test_pmcs_setup.py."""
import hashlib
from pathlib import Path
import tempfile
import shutil
import uuid
import unittest

from pmcs_setup import validate


class LoadiineTests(unittest.TestCase):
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


if __name__ == "__main__":
    unittest.main()
