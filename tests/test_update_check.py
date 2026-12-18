"""The desktop app's update check (o2n_fetch.py updates): a saved, made-up
GitHub release list; the end-to-end case answers from a loopback server."""
import http.server
import json
import os
from pathlib import Path
import subprocess
import sys
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/engine"))
import o2n_fetch as f

PAGE = "https://github.com/example/pkp2nx/releases/tag/"


def rel(tag, pre=False, draft=False):
    return {"tag_name": tag, "prerelease": pre, "draft": draft, "html_url": PAGE + tag}


# Newest first, as GitHub lists them: the fixed test feed, a draft, a test
# build newer than the full release, the full release, older ones.
REPLY = [rel("testing", pre=True), rel("vPKP1.3-pre1", pre=True, draft=True),
         rel("vPKP1.2-pre2", pre=True), rel("vPKP1.2-pre1", pre=True), rel("vPKP1.1"),
         rel("vPKP1.0.1"), rel("vPKP1.0"), rel("nightly")]


class Versions(unittest.TestCase):
    def test_order(self):
        k = f.version_key
        self.assertLess(k("PKP1.0"), k("PKP1.0.1"))
        self.assertLess(k("PKP1.0.1"), k("PKP1.1"))
        self.assertLess(k("PKP1.1"), k("PKP1.2-pre1"))
        self.assertLess(k("PKP1.2-pre1"), k("PKP1.2-pre2"))
        self.assertLess(k("PKP1.2-pre9"), k("PKP1.2-pre10"))
        self.assertLess(k("PKP1.2-pre10"), k("PKP1.2"))
        self.assertLess(k("PKP1.2"), k("PKP1.2.1-pre1"))
        self.assertEqual(k("vPKP1.2"), k("PKP1.2.0"))
        for bad in ("testing", "", None, "PKP", "1.2", "PKP1.2-rc1", "PKP1.2 "):
            self.assertIsNone(k(bad), bad)


class Decide(unittest.TestCase):
    def test_up_to_date(self):
        self.assertEqual(f.decide_update(REPLY, "PKP1.1", False)["state"], "up_to_date")

    def test_release(self):
        r = f.decide_update(REPLY, "PKP1.0.1", False)
        self.assertEqual((r["state"], r["version"], r["url"]), ("release", "PKP1.1", PAGE + "vPKP1.1"))

    def test_test_build(self):
        r = f.decide_update(REPLY, "PKP1.1", True)
        self.assertEqual((r["state"], r["version"]), ("test", "PKP1.2-pre2"))
        # An older install hears of the newest test build when it is newer.
        self.assertEqual(f.decide_update(REPLY, "PKP1.0", True)["version"], "PKP1.2-pre2")

    def test_testers_without_the_switch(self):
        # On a test build with test builds off: nothing until the full release.
        self.assertEqual(f.decide_update(REPLY, "PKP1.2-pre1", False)["state"], "up_to_date")
        later = [rel("vPKP1.2")] + REPLY
        r = f.decide_update(later, "PKP1.2-pre2", False)
        self.assertEqual((r["state"], r["version"]), ("release", "PKP1.2"))
        # With the switch on, a full release newer than every test build wins.
        r = f.decide_update(later, "PKP1.2-pre2", True)
        self.assertEqual((r["state"], r["version"]), ("release", "PKP1.2"))

    def test_left_out(self):
        only = [rel("testing", pre=True), rel("vPKP9.9", draft=True), rel("nightly")]
        self.assertEqual(f.decide_update(only, "PKP1.0", True)["state"], "up_to_date")
        self.assertEqual(f.decide_update({"message": "x"}, "PKP1.0", True)["state"], "up_to_date")
        odd = [{"tag_name": "vPKP2.0", "html_url": "https://evil.example/x"}]
        self.assertEqual(f.decide_update(odd, "PKP1.0", False)["url"], "")

    def test_bad_version(self):
        with self.assertRaises(f.Failure):
            f.decide_update(REPLY, "dev", False)


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        ok = self.path == "/repos/example/pkp2nx/releases?per_page=30"
        body = json.dumps(REPLY if ok else {"message": "Not Found"}).encode()
        self.send_response(200 if ok else 404)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


class EndToEnd(unittest.TestCase):
    def test_command(self):
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        try:
            env = dict(os.environ, O2N_GITHUB_API="http://127.0.0.1:%d" % srv.server_port)
            out = subprocess.run([sys.executable, "-I", str(ROOT / "tools/engine/o2n_fetch.py"),
                                  "updates", "example/pkp2nx", "PKP1.1", "--testing"],
                                 env=env, capture_output=True, text=True, timeout=60)
        finally:
            srv.shutdown()
        lines = [json.loads(l) for l in out.stdout.splitlines() if l.strip()]
        results = [l for l in lines if l.get("type") == "result" or "data" in l]
        self.assertTrue(results, out.stdout + out.stderr)
        data = results[-1]["data"]
        self.assertEqual((data["state"], data["version"]), ("test", "PKP1.2-pre2"))


if __name__ == "__main__":
    prog = unittest.main(exit=False, verbosity=1)
    ok = prog.result.wasSuccessful()
    print("CHECK_UPDATES_PASS" if ok else "CHECK_UPDATES_FAIL")
    sys.exit(0 if ok else 1)
