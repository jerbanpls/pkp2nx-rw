"""Exercise the real toolkit extractor and folder card with the built Switch files."""
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "tools/engine")]
import o2n_card as card
import o2n_fetch as fetch
import o2n_payload as payload
import sdftp

BUILD = Path(os.environ.get("SWITCH_BUILD", ROOT / "build"))


class Release(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.checkout = self.base / "checkout"
        self.sd = card.LocalCard(str(self.base))
        self.addCleanup(setattr, sdftp, "REPO", sdftp.REPO)
        sdftp.REPO = str(self.checkout)

    def install(self, missing=None, stale=False, damage=False):
        archive = self.base / "switch.zip"
        osname, arch = fetch.system_tag()
        files = {}
        with zipfile.ZipFile(archive, "w") as z:
            for name in (*payload.NAMES, payload.INDEX):
                if missing == name:
                    continue
                data = (BUILD / name).read_bytes()
                files["build/" + name] = hashlib.sha256(data).hexdigest()
                z.writestr("build/" + name, data + (b"x" if damage else b""))
            z.writestr("manifest.json", json.dumps(dict(os=osname, arch=arch, files=files,
                                                        commit="old" if stale else "new")))
        fetch.install_toolkit(archive, archive.name, "digest", self.checkout,
                              dict(commit="new", ref="tag"), self.base)

    def test_partial(self):
        for name in (*payload.NAMES, payload.INDEX):
            with self.subTest(name=name), self.assertRaises(fetch.Failure):
                self.install(missing=name)
        with self.assertRaises(fetch.Failure):
            self.install(stale=True)
        with self.assertRaises(fetch.Failure):
            self.install(damage=True)
        self.assertFalse(self.checkout.exists())

    def test_copy(self):
        self.install()
        self.assertTrue(fetch.toolkit_installed(self.checkout, "new", "digest"))
        kit = self.base / card.RESCUE_DIR.lstrip("/")
        kit.mkdir(parents=True)
        (kit / "inventory").write_bytes(b"preserve")
        for _ in range(2):
            self.assertTrue(sdftp.push_settings_app(self.sd))
        for path in (card.ROOT + "/PKP2NX.nro", card.RESCUE_APP):
            self.assertEqual(Path(self.sd.at(path)).read_bytes(), (BUILD / Path(path).name).read_bytes())
        self.assertEqual((kit / "inventory").read_bytes(), b"preserve")
        with self.assertRaises(card.CardError):
            card.owned(card.RESCUE_APP)
        mixed = self.checkout / "build/PKP2NX-Rescue.nro"
        mixed.write_bytes(mixed.read_bytes() + b"stale")
        self.assertFalse(fetch.toolkit_installed(self.checkout, "new", "digest"))
        with self.assertRaises(card.CardError):
            sdftp.push_settings_app(self.sd)


if __name__ == "__main__":
    unittest.main()
