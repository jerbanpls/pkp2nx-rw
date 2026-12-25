"""The desktop app's self-update: SHA256SUMS signed in the release worktree
(scripts/sign-sums.py), downloaded and checked by the fetcher
(o2n_fetch.py app-update) from a stand-in GitHub on this machine. A
throwaway key signs here; the production key is only compared, never used."""
import hashlib
import http.server
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("o2n_fetch", ROOT / "tools/engine/o2n_fetch.py")
fetch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fetch)


def sign(sums, seed_path, fingerprint, tag="vPKP9.0"):
    return subprocess.run([sys.executable, "-I", str(ROOT / "scripts/sign-sums.py"), str(sums),
                           "--tag", tag, "--seed", str(seed_path), "--fingerprint", fingerprint],
                          capture_output=True, text=True)




class Server(http.server.ThreadingHTTPServer):
    pass


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        body = self.server.routes.get(self.path.split("?")[0])
        if body is None:
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class AppUpdate(unittest.TestCase):
    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.dir = Path(self.td.name)
        self.seed = self.dir / "test.seed"
        self.seed.write_bytes(os.urandom(32))
        os.chmod(self.seed, 0o600)
        self.srv = Server(("127.0.0.1", 0), Handler)
        self.srv.routes = {}
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.base = "http://127.0.0.1:%d" % self.srv.server_address[1]
        os.environ["O2N_GITHUB_API"] = self.base
        self.asset = fetch.app_asset()

    def tearDown(self):
        self.srv.shutdown()
        os.environ.pop("O2N_GITHUB_API", None)
        self.td.cleanup()

    def publish(self, app=b"new app", sums_extra=b"", tamper=False, prerelease=False,
                signed_tag="vPKP9.0"):
        """A release vPKP9.0 with the app, SHA256SUMS and its signature."""
        sums = self.dir / "SHA256SUMS"
        sums.write_bytes(("%s  %s\n" % (hashlib.sha256(app).hexdigest(), self.asset)).encode() +
                         sums_extra)
        r = sign(sums, self.seed, self.fp, signed_tag)
        self.assertEqual(r.returncode, 0, r.stderr)
        sig = (self.dir / "SHA256SUMS.sig").read_bytes()
        body = sums.read_bytes() + (b"# changed\n" if tamper else b"")
        names = {self.asset: app, "SHA256SUMS": body, "SHA256SUMS.sig": sig}
        rel = {"tag_name": "vPKP9.0", "draft": False, "prerelease": prerelease,
               "html_url": "https://github.com/o/r/releases/tag/vPKP9.0",
               "assets": [{"name": n, "browser_download_url": self.base + "/dl/" + n}
                          for n in names]}
        self.srv.routes = {"/repos/o/r/releases": json.dumps([rel]).encode(),
                           "/repos/o/r/releases/tags/vPKP9.0": json.dumps(rel).encode()}
        self.srv.routes.update({"/dl/" + n: b for n, b in names.items()})

    @property
    def pk(self):
        """The throwaway key's public half, from Monocypher (as sign-sums builds it)."""
        if not hasattr(self, "_pk"):
            code = ("import ctypes,importlib.util,tempfile;"
                    "sp=importlib.util.spec_from_file_location('s',%r);"
                    "m=importlib.util.module_from_spec(sp);sp.loader.exec_module(m);"
                    "c=m.crypto(tempfile.mkdtemp());sk=ctypes.create_string_buffer(64);"
                    "pk=ctypes.create_string_buffer(32);"
                    "c.crypto_ed25519_key_pair(sk,pk,ctypes.create_string_buffer(open(%r,'rb').read()));"
                    "print(pk.raw.hex())") % (str(ROOT / "scripts/sign-sums.py"), str(self.seed))
            out = subprocess.run([sys.executable, "-I", "-c", code], capture_output=True,
                                 text=True, check=True)
            self._pk = bytes.fromhex(out.stdout.strip())
        return self._pk

    @property
    def fp(self):
        return self.pk.hex()[:16]

    def run_update(self, version="PKP1.2.3"):
        # The throwaway key in place of the production key.
        return fetch.cmd_app_update("o/r", version, str(self.dir / "updates"), key=self.pk)

    def test_good_release_is_downloaded_and_checked(self):
        self.publish()
        r = self.run_update()
        self.assertEqual((r["state"], r["version"], r["asset"]), ("release", "PKP9.0", self.asset))
        self.assertEqual(Path(r["file"]).read_bytes(), b"new app")

    def test_a_download_that_waits_is_not_fetched_again(self):
        self.publish()
        file = Path(self.run_update()["file"])
        self.srv.routes["/dl/" + self.asset] = None
        self.assertEqual(Path(self.run_update()["file"]), file)
        # One that is not the signed file any more is.
        file.write_bytes(b"damaged")
        self.srv.routes["/dl/" + self.asset] = b"new app"
        self.assertEqual(Path(self.run_update()["file"]).read_bytes(), b"new app")

    def test_older_downloads_go(self):
        older, other = self.dir / "updates/vPKP8.0", self.dir / "updates/mine"
        for folder, name in ((older, "SHA256SUMS"), (other, "notes.txt")):
            folder.mkdir(parents=True)
            (folder / name).write_text("x")
        self.publish()
        self.run_update()
        self.assertEqual(sorted(p.name for p in (self.dir / "updates").iterdir()), ["mine", "vPKP9.0"])

    def test_tampered_checksum_list_is_refused(self):
        self.publish(tamper=True)
        with self.assertRaises(fetch.Failure) as e:
            self.run_update()
        self.assertEqual(e.exception.code, "bad_signature")

    def test_an_older_signed_list_under_a_newer_tag_is_refused(self):
        self.publish(signed_tag="vPKP1.0")
        with self.assertRaises(fetch.Failure) as e:
            self.run_update()
        self.assertEqual(e.exception.code, "bad_signature")

    def test_a_download_address_outside_github_is_refused(self):
        self.publish()
        os.environ["O2N_GITHUB_API"] = "http://127.0.0.2:1"
        with self.assertRaises(fetch.Failure) as e:
            self.run_update()
        os.environ["O2N_GITHUB_API"] = self.base
        self.assertIn(e.exception.code, ("bad_answer", "network"))

    def test_wrong_file_is_refused_and_removed(self):
        self.publish()
        self.srv.routes["/dl/" + self.asset] = b"something else"
        with self.assertRaises(fetch.Failure) as e:
            self.run_update()
        self.assertEqual(e.exception.code, "hash_mismatch")
        self.assertFalse(list((self.dir / "updates").rglob(self.asset)))

    def test_up_to_date_downloads_nothing(self):
        self.publish()
        self.assertEqual(self.run_update("PKP9.0")["state"], "up_to_date")
        self.assertFalse((self.dir / "updates").exists())

    def test_test_builds_are_never_offered(self):
        self.publish(prerelease=True)
        self.assertEqual(self.run_update()["state"], "up_to_date")

    def test_a_test_build_only_when_asked_for(self):
        self.publish(prerelease=True)
        r = fetch.cmd_app_update("o/r", "PKP1.2.3", str(self.dir / "updates"), testing=True,
                                 key=self.pk)
        self.assertEqual((r["state"], r["version"]), ("test", "PKP9.0"))
        self.assertEqual(Path(r["file"]).read_bytes(), b"new app")

    def test_wrong_fingerprint_is_refused(self):
        sums = self.dir / "SHA256SUMS"
        sums.write_bytes(b"x")
        r = sign(sums, self.seed, "6c55c3b9c8c04488")
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse((self.dir / "SHA256SUMS.sig").exists())


class Keys(unittest.TestCase):
    def test_fetcher_key_is_the_consoles_production_key(self):
        text = (ROOT / "games/pokopia/swupd_key.h.in").read_text()
        m = re.search(r"updateProdKey\[32\] = \{([0-9,]+)\}", text)
        self.assertEqual(bytes(map(int, m.group(1).split(","))), fetch.PROD_KEY)

    def test_rfc8032_vector_and_a_bad_signature(self):
        pk = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
        sig = bytes.fromhex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555f"
                            "b8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b")
        self.assertTrue(fetch.ed25519_ok(pk, b"", sig))
        self.assertFalse(fetch.ed25519_ok(pk, b"x", sig))
        self.assertFalse(fetch.ed25519_ok(pk, b"", sig[:63] + bytes([sig[63] ^ 1])))


if __name__ == "__main__":
    unittest.main()
