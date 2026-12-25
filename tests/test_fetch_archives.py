# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What the download helper refuses in archives, and that it accepts a good
source archive (tools/engine/o2n_fetch.py). Made-up archives only."""
import io
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/engine"))
import o2n_fetch as fetch  # noqa: E402

SHA = "1" * 40


def archive(path, names, comment=SHA, link=False):
    with zipfile.ZipFile(path, "w") as z:
        for name in names:
            info = zipfile.ZipInfo(name)
            info.external_attr = (0o120777 if link else 0o100644) << 16
            z.writestr(info, b"data")
        z.comment = comment.encode()


class Archives(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = Path(temp.name)
        fetch.OUT = io.StringIO()

    def install(self, names, **how):
        archive(self.dir / "a.zip", names, **how)
        work = self.dir / "work"
        work.mkdir(exist_ok=True)
        fetch.install_source(self.dir / "a.zip", {"commit": SHA}, str(self.dir / "out"),
                             str(work), "it")

    def test_good(self):
        self.install(["top/tools/engine/o2n_engine.py"])
        self.assertTrue((self.dir / "out/tools/engine/o2n_engine.py").is_file())
        self.assertTrue((self.dir / "out" / fetch.SOURCE_FILE).is_file())

    def test_refused(self):
        engine = "top/tools/engine/o2n_engine.py"
        for names, how, code in (
                ([engine], {"comment": "2" * 40}, "bad_archive"),
                ([engine, "other/x"], {}, "bad_archive"),
                ([engine, "top/../x"], {}, "unsafe_archive"),
                ([engine, "/x"], {}, "unsafe_archive"),
                ([engine, "top\\x"], {}, "unsafe_archive"),
                ([engine], {"link": True}, "unsafe_archive"),
                (["top/x"], {}, "not_ounce2nx")):
            with self.subTest(names=names, **how):
                with self.assertRaises(fetch.Failure) as caught:
                    self.install(names, **how)
                self.assertEqual(caught.exception.code, code)
                self.assertFalse((self.dir / "out").exists())


if __name__ == "__main__":
    unittest.main()
