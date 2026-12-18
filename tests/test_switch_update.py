"""Exercise real Ed25519 and the files emitted by build-switch-update.py."""
import importlib.util
import os
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("package_update",
    Path(__file__).resolve().parents[1] / "scripts/build-switch-update.py")
u = importlib.util.module_from_spec(spec)
spec.loader.exec_module(u)


class UpdateTest(unittest.TestCase):
    def test_incompatible_review(self):
        meta = u.json.loads((u.OUT / u.MANIFEST).read_bytes())
        _, game, module = u.profile()
        evidence = dict(game=game, module=module, **u.requirements())
        for field in evidence:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "PC needed"):
                u.reviewed_profile(None, None, None, meta, None,
                                   dict(evidence, **{field: "unknown"}), None)

    def test_signed_package(self):
        c = u.crypto()
        _, pk = u.pair(c, (u.STATE / "test.seed").read_bytes())
        msg = (u.OUT / u.MANIFEST).read_bytes()
        sig = (u.OUT / (u.MANIFEST + ".sig")).read_bytes()
        u.verify(c, pk, msg, sig, u.OUT)
        for k, m, s in [(os.urandom(32), msg, sig), (pk, msg, b""),
                        (pk, msg, sig[:-1] + bytes([sig[-1] ^ 1])),
                        (pk, msg[:-1] + bytes([msg[-1] ^ 1]), sig)]:
            with self.assertRaisesRegex(ValueError, "Bad signature"):
                u.verify(c, k, m, s, u.OUT)
        folder = u.STATE / "negative"
        folder.mkdir(exist_ok=True)
        for name in u.FILES:
            (folder / name).write_bytes((u.OUT / name).read_bytes())
        for name in u.FILES:
            data = (u.OUT / name).read_bytes()
            (folder / name).write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
            with self.assertRaisesRegex(ValueError, "Invalid payload"):
                u.verify(c, pk, msg, sig, folder)
            (folder / name).write_bytes(data)


if __name__ == "__main__":
    unittest.main()
