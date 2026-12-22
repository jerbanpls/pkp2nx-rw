"""Synthetic logs only. The test receiver binds only to loopback."""
import ipaddress
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.error

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/logdrop"))
import logdrop as ld


class LogTest(unittest.TestCase):
    def setUp(self):
        private = ROOT / "private"
        private.mkdir(exist_ok=True)
        self.repo = Path(tempfile.mkdtemp(dir=private, prefix="log-test-"))
        self.logs = self.repo / "private/logs/sample"
        (self.logs / "demo").mkdir(parents=True)
        (self.logs / "demo/last.log").write_bytes(b"hello\x00world")
        (self.logs / "last-summary.txt").write_bytes(b"summary")
        for name in ("capture.bin", "drawdump.txt", "logs.ini", "x.part"):
            (self.logs / name).write_bytes(b"excluded")

    def test_format(self):
        for name in ("../bad.log", "/bad.log", "x/../../bad.log", "meta.txt", "x.bin"):
            with self.assertRaises(ld.BundleError):
                ld.parse(b"PKPLOGS1\nsource=switch\n\n=== " + name.encode() + b" 1\nx")
        with self.assertRaises(ld.BundleError):
            ld.parse(b"x" * (ld.MAX_BODY + 1))
        data = b"a" * ld.MAX_FILE + b"tail"
        body = ld.build({"source": "desktop"}, [(str(i)+".log", data) for i in range(5)])
        files = ld.parse(body)[1]
        self.assertEqual(len(files), 3)
        self.assertEqual(files[0][1], data[-ld.MAX_FILE:])

    def test_native(self):
        exe = self.repo / "bundle"
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", ROOT / "src/settings",
                        ROOT / "tests/log_bundle.cpp", "-o", exe], check=True)
        body = subprocess.check_output([exe, self.logs])
        header, files = ld.parse(body)
        self.assertEqual(header["source"], "switch")
        self.assertEqual(dict(files), dict(ld.pack_folder(self.logs)))
        self.assertEqual(len(files), 2)

    def test_https(self):
        state = self.repo / "receiver"
        subprocess.run([sys.executable, ld.__file__, "prepare", "--address", "127.0.0.1",
                        "--state", state], check=True)
        config = self.repo / "private/logs-send"
        shutil.copytree(state / "client", config)
        url, token, ca = ld.read_config(config)
        nets = [ipaddress.ip_network("127.0.0.1/32")]
        with ld.make_server(state, "127.0.0.1", ld.PORT, nets) as server:
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                (self.repo / "scripts").mkdir()
                for pattern in ("sdftp*.py", "card_*.py", "o2n_card.py", "o2n_profile.py"):
                    for part in (ROOT / "scripts").glob(pattern):
                        shutil.copy(part, self.repo / "scripts")
                (self.repo / "tools").mkdir()
                shutil.copytree(ROOT / "tools/logdrop", self.repo / "tools/logdrop")
                rid = subprocess.check_output([sys.executable, self.repo / "scripts/sdftp.py",
                                               "send-logs", self.logs], text=True).strip()
                report = state / "inbox" / rid
                self.assertEqual((report / "demo/last.log").read_bytes(), b"hello\x00world")
                self.assertIn("files=2", (report / "meta.txt").read_text())
                out = subprocess.check_output([sys.executable, ROOT / "tools/engine/o2n_engine.py",
                                               "--repo", self.repo, "send-logs", self.logs], text=True)
                self.assertIn("id", next(json.loads(line)["data"] for line in out.splitlines()
                                         if '"data"' in line))
                for wrong in (True, False):
                    if not wrong:
                        nets.clear()
                    with self.assertRaises(urllib.error.HTTPError) as err:
                        ld.send(b"bad", url, ("1" if token[0] == "0" else "0") + token[1:]
                                if wrong else token, ca)
                    err.exception.close()
                    self.assertEqual(err.exception.code, 403)
                self.assertEqual(len(list((state / "inbox").iterdir())), 2)
            finally:
                server.shutdown()
                thread.join()


if __name__ == "__main__":
    unittest.main()
