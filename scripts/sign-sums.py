#!/usr/bin/env python3
"""Signs a release's SHA256SUMS for the desktop app's self-update: writes
SHA256SUMS.sig (raw Ed25519, 64 bytes) with the production key that signs the
console's updates, then checks it twice: with Monocypher and with the
desktop fetcher's own check (tools/engine/o2n_fetch.py), against the public
key the fetcher carries.

Run in the release worktree, where the key is; the key never leaves it.

The signature covers the release's tag and the list (o2n_fetch.signed_message),
so an older release's signed list cannot pass under a newer tag.

usage: scripts/sign-sums.py SHA256SUMS --tag vPKP1.2.3
                            [--seed private/swupd/prod.seed]
                            [--fingerprint 6c55c3b9c8c04488]
"""
import argparse
import ctypes
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROD_FINGERPRINT = "6c55c3b9c8c04488"


def crypto(work):
    src = ROOT / "third_party/monocypher/src"
    lib = Path(work) / "sign.so"
    subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-I", str(src), str(src / "monocypher.c"),
                    str(src / "optional/monocypher-ed25519.c"), "-o", str(lib)], check=True)
    c = ctypes.CDLL(str(lib))
    ptr = ctypes.c_void_p
    c.crypto_ed25519_key_pair.argtypes = [ptr, ptr, ptr]
    c.crypto_ed25519_sign.argtypes = [ptr, ptr, ptr, ctypes.c_size_t]
    c.crypto_ed25519_check.argtypes = [ptr, ptr, ptr, ctypes.c_size_t]
    c.crypto_ed25519_check.restype = ctypes.c_int
    return c


def fetcher():
    spec = importlib.util.spec_from_file_location("o2n_fetch", ROOT / "tools/engine/o2n_fetch.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("sums", type=Path)
    ap.add_argument("--tag", required=True, help="the release's tag, such as vPKP1.2.3")
    ap.add_argument("--seed", type=Path, default=ROOT / "private/swupd/prod.seed")
    ap.add_argument("--fingerprint", default=PROD_FINGERPRINT,
                    help="the public key's first 16 hex digits it must have")
    a = ap.parse_args(argv)
    seed = a.seed.read_bytes()
    if len(seed) != 32 or a.seed.is_symlink() or a.seed.stat().st_mode & 0o077:
        sys.exit("sign-sums: %s is not a protected 32-byte seed" % a.seed)
    f = fetcher()
    msg = f.signed_message(a.tag, a.sums.read_bytes())
    with tempfile.TemporaryDirectory(prefix="o2n-sign-") as work:
        c = crypto(work)
        sk, pk = ctypes.create_string_buffer(64), ctypes.create_string_buffer(32)
        c.crypto_ed25519_key_pair(sk, pk, ctypes.create_string_buffer(seed))
        if pk.raw.hex()[:16] != a.fingerprint:
            sys.exit("sign-sums: the key's fingerprint is %s, not %s" % (pk.raw.hex()[:16],
                                                                         a.fingerprint))
        sig = ctypes.create_string_buffer(64)
        c.crypto_ed25519_sign(sig, sk, msg, len(msg))
        ok_mono = c.crypto_ed25519_check(sig, pk.raw, msg, len(msg)) == 0
    ok_fetch = f.ed25519_ok(pk.raw, msg, sig.raw)
    if a.fingerprint == PROD_FINGERPRINT and pk.raw != f.PROD_KEY:
        sys.exit("sign-sums: the fetcher's key is not this key")
    if not (ok_mono and ok_fetch):
        sys.exit("sign-sums: the signature does not check (monocypher %s, fetcher %s)" %
                 (ok_mono, ok_fetch))
    out = a.sums.with_name(a.sums.name + ".sig")
    out.write_bytes(sig.raw)
    print("sign-sums: %s signed for %s by key %s; checked by monocypher and the fetcher" %
          (out, a.tag, pk.raw.hex()[:16]))


if __name__ == "__main__":
    main()
