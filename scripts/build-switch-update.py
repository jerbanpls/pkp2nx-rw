#!/usr/bin/env python3
"""Build and verify a signed Switch update: test channel (private server) or prod (GitHub Releases)."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
PRIVATE = ROOT / "private"
STATE = PRIVATE / "swupd"
OUT = STATE / "package"
MANIFEST = "pkp2nx-switch-update.json"
FILES = ("pkp2nx-game.nso", "PKP2NX.nro")
LIMIT = 16 * 1024 * 1024


def require(value, message):
    if not value:
        raise ValueError(message)


def crypto():
    src = ROOT / "third_party/monocypher/src"
    lib = STATE / "sign.so"
    subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-I", src, src / "monocypher.c",
                    src / "optional/monocypher-ed25519.c", "-o", lib], check=True)
    c = ctypes.CDLL(str(lib))
    ptr = ctypes.c_void_p
    c.crypto_ed25519_key_pair.argtypes = [ptr, ptr, ptr]
    c.crypto_ed25519_key_pair.restype = None
    c.crypto_ed25519_sign.argtypes = [ptr, ptr, ptr, ctypes.c_size_t]
    c.crypto_ed25519_sign.restype = None
    c.crypto_ed25519_check.argtypes = [ptr, ptr, ptr, ctypes.c_size_t]
    c.crypto_ed25519_check.restype = ctypes.c_int
    return c


def pair(c, seed):
    require(len(seed) == 32, "Invalid test seed")
    sk, pk = ctypes.create_string_buffer(64), ctypes.create_string_buffer(32)
    c.crypto_ed25519_key_pair(sk, pk, ctypes.create_string_buffer(seed))
    return sk, pk.raw


def sign(c, sk, msg):
    sig = ctypes.create_string_buffer(64)
    c.crypto_ed25519_sign(sig, sk, msg, len(msg))
    return sig.raw


def verify(c, pk, msg, sig, folder):
    require(len(pk) == 32 and len(sig) == 64 and len(msg) <= 8192 and
            c.crypto_ed25519_check(sig, pk, msg, len(msg)) == 0, "Bad signature")
    data = json.loads(msg)
    require([f["name"] for f in data["files"]] == list(FILES), "Wrong files")
    for item in data["files"]:
        path = folder / item["name"]
        require(0 < item["size"] <= LIMIT and path.stat().st_size == item["size"]
                and hashlib.sha256(path.read_bytes()).hexdigest() == item["sha256"],
                "Invalid payload " + item["name"])
    return data


def profile():
    src = ROOT / "games/pokopia"
    tid = re.search(r"(?m)^title_id\s*=\s*0x([0-9a-fA-F]{16})\s*$",
                    (src / "profile.ini").read_text())[1].lower()
    ver = (src / "versions/720896/version.ini").read_text()
    game = re.search(r"(?m)^game_version\s*=\s*([\d.]+)", ver)[1]
    module = re.search(r"(?m)^module_id\s*=\s*main\s+([a-fA-F0-9]+)", ver)[1]
    return tid, game, module.lower()



def compiler_of_packs(program, source_id, changes):
    """The compiler an update names: consoles that see another one than before ask for new
    shader packs. A compiler that makes the same modules as the one of an earlier release
    (tools/shaders/uam/changes.json: only empty rules since) goes by that one's hash."""
    at = next((i for i, c in enumerate(changes) if c["id"] == source_id), None)
    require(at is not None, "Shader compiler not in tools/shaders/uam/changes.json")
    while at > 0 and "program" not in changes[at] and changes[at].get("rule") == []:
        at -= 1
    return changes[at].get("program", program)


def requirements():
    """Hashes of the actual compiler and inputs to the two metadata recipes."""
    def stamp(*files):
        parts = [hashlib.sha256((ROOT / name).read_bytes()).digest() for name in files]
        return hashlib.sha256(b"".join(parts)).hexdigest()
    require((ROOT / "app/build/game/uam-kind").read_text().strip() == "o2n",
            "Unknown shader compiler")
    uam = ROOT / "external/bin/o2n-uam"
    source_id = subprocess.check_output([uam, "--o2n-id"], text=True).strip()
    changes = json.loads((ROOT / "tools/shaders/uam/changes.json").read_text())["changes"]
    program = hashlib.sha256(uam.read_bytes()).hexdigest()
    return dict(compiler=compiler_of_packs(program, source_id, changes),
                npdm=stamp("config/game.npdm.json", "scripts/pack-game.py", "games/pokopia/profile.ini"),
                nacp=stamp("scripts/pack-game.py", "games/pokopia/profile.ini",
                           "games/pokopia/versions/720896/version.ini"))


PACKS = ["shaders.pack"] + [f"shaders.{i}.pack" for i in range(1, 8)] + [
    "shaders.fix.pack", "shaders.sbuf", "shaders.gsfold", "movies.pack"]


def reviewed_profile(dst, c, sk, meta, game, evidence, kit):
    """Compare documented installed provenance with target requirements offline.
    No unknown fields are filled from the new build on behalf of the operator.
    """
    tid, version, module = profile()
    req = requirements()
    comp = meta["compatibility"]
    require(version == "3.0.0" and comp["game"] == version and comp["module"] == module
            and meta["title_id"] == tid and not meta["pc_required"], "PC needed: profile")
    require(evidence == dict(game=version, module=module, **req)
            and all(comp[k] == v for k, v in req.items()), "PC needed: provenance mismatch")
    lines = ["review-v2", hashlib.sha256((kit / "inventory").read_bytes()).hexdigest(),
             req["compiler"], req["npdm"], req["nacp"]]
    gap = False
    for i, name in enumerate(PACKS):
        f = game / name
        require(not f.is_symlink(), "Unexpected link")
        if not f.exists():
            require(i != 0, "Missing shader pack")
            if i < 8:
                gap = True
            lines.append("-")
            continue
        require(i >= 8 or not gap, "Missing intermediate shader part")
        size = f.stat().st_size
        require(f.is_file() and size >= 8, "Invalid side file")
        with f.open("rb") as stream:
            start = stream.read(4096)
            stream.seek(max(0, size - 4096))
            end = stream.read(4096)
        require(i >= 9 or start[:8] in (b"O2NSHPK1", b"PKPSHPK2"), "Unexpected shader pack")
        lines.append(f"{size} " + hashlib.sha256(start + end).hexdigest())
    body = ("\n".join(lines) + "\n").encode()
    dst.mkdir(exist_ok=True, parents=True)
    for name, data in [("review", body), ("review.sig", sign(c, sk, body)),
                       ("unused", f"{meta['sequence']}\n".encode())]:
        with (dst / name).open("xb") as stream:
            stream.write(data)


def make_kit(dst, c, sk, meta, game_ini, original):
    """Caller has verified the PC backup and the signed target package."""
    require(len(original) == 3 and any(original[1:]) and game_ini, "Missing originals")
    require(not dst.exists(), "Preserve previous recovery kit")
    dst.mkdir(parents=True)
    old = original[0]
    start = old[64:72].hex() if old else "-"
    require(start != meta["runtime_build_id"], "Same runtime")
    lines = [" ".join(("rescue-v1", *profile(), hashlib.sha256(game_ini).hexdigest(),
                       str(meta["sequence"]), start, meta["runtime_build_id"]))]
    for i, raw in enumerate(original):
        target = meta["files"][int(i != 0)]["sha256"]
        checksum = "-"
        if raw is not None:
            require(0 < len(raw) <= LIMIT, "Bad starting size")
            checksum = hashlib.sha256(raw).hexdigest()
            require(checksum != target, "Need distinct A and B")
            path = dst / f"original-{i}.bin"
            path.write_bytes(raw)
            require(path.read_bytes() == raw, "Backup read-back failed")
        lines.append(f"{i} {len(raw or b'')} {checksum} {target}")
    data = ("\n".join(lines) + "\n").encode()
    (dst / "inventory").write_bytes(data)
    (dst / "inventory.sig").write_bytes(sign(c, sk, data))


def seed(state, name, create):
    path = state / name
    if not path.exists():
        require(create, "Missing " + name)
        with path.open("xb") as f:
            f.write(os.urandom(32))
    require(not path.is_symlink() and path.stat().st_mode & 0o077 == 0, "Protect the local seed")
    return path.read_bytes()


def load_keys(c, state, channel, new_prod_key=False):
    """Returns (sk, pk, test_pk, prod_pk); prod_pk is None without prod.seed.
    Never makes a production key unless asked: a new key locks shipped
    consoles out of every later update."""
    header = (state / "swupd_key.h").exists()
    test_exists = (state / "test.seed").exists()
    require(test_exists or (channel == "test" and not header), "Missing original test key")
    test_sk, test_pk = pair(c, seed(state, "test.seed", True))
    prod_exists = (state / "prod.seed").exists()
    if channel == "prod":
        require(prod_exists or new_prod_key,
                "No production key here. Copy prod.seed from the release worktree or backup.")
    else:
        require(not new_prod_key, "--new-prod-key needs --channel prod")
    prod_sk = prod_pk = None
    if prod_exists or (channel == "prod" and new_prod_key):
        require(not (prod_exists and new_prod_key), "A production key already exists")
        prod_sk, prod_pk = pair(c, seed(state, "prod.seed", new_prod_key))
    if channel == "prod":
        return prod_sk, prod_pk, test_pk, prod_pk
    return test_sk, test_pk, test_pk, prod_pk


def header_text(test_pk, prod_pk, tid, module, game, repo):
    ready = prod_pk is not None
    return ("static const unsigned char updateKey[32] = {" +
            ",".join(map(str, test_pk)) + "};\n" +
            "static const unsigned char updateProdKey[32] = {" +
            ",".join(map(str, prod_pk if ready else bytes(32))) + "};\n" +
            "static constexpr bool updateProdReady = " + ("true" if ready else "false") + ";\n" +
            f'static constexpr char updateTitle[] = "{tid}";\n' +
            f'static constexpr char updateModule[] = "{module}";\n' +
            f'static constexpr char updateGame[] = "{game}";\n' +
            f'static constexpr char updateRepo[] = "{repo}";\n')


def key_lines(text):
    found = {}
    for name in ("updateKey", "updateProdKey"):
        m = re.search(r"\b" + name + r"\[32\] = \{([0-9,]+)\}", text)
        found[name] = m.group(1) if m else None
    found["ready"] = "updateProdReady = true" in text or (
        "updateProdReady" not in text and found["updateProdKey"] is not None)
    return found


def write_header(state, header):
    """Rewrites swupd_key.h, but never with a different signing key."""
    h = state / "swupd_key.h"
    if h.exists():
        old, new = key_lines(h.read_text()), key_lines(header)
        require(old["updateKey"] == new["updateKey"], "Signing key changed. Reconcile first.")
        if old["ready"]:
            require(new["ready"] and old["updateProdKey"] == new["updateProdKey"],
                    "Signing key changed. Reconcile first.")
    h.write_text(header)


def build():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True)
    parser.add_argument("--sequence", required=True, type=int)
    parser.add_argument("--notes", required=True)
    parser.add_argument("--channel", choices=("test", "prod"), default="test")
    parser.add_argument("--new-prod-key", action="store_true",
                        help="create the production signing key (once, ever; back it up)")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--compatible-baseline", help="reviewed local installation identifier")
    group.add_argument("--pc-reason", help="why this update requires the PC")
    args = parser.parse_args()
    require(0 < args.sequence <= 2147483647, "Invalid sequence")
    for value in (args.version, args.compatible_baseline or "unknown"):
        require(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,47}", value), "Invalid identifier")
    for value in (args.notes, args.pc_reason or "none"):
        require(0 < len(value) <= 384 and value.isascii() and value.isprintable()
                and not set(value).intersection('"\\'), "Use plain printable text without quotes or slashes")
    os.umask(0o077)
    STATE.mkdir(parents=True, exist_ok=True)
    c = crypto()
    sk, pk, test_pk, prod_pk = load_keys(c, STATE, args.channel, args.new_prod_key)
    tid, game, module = profile()
    remote_url = subprocess.check_output(["git", "-C", ROOT, "remote", "get-url", "origin"], text=True).strip()
    m = re.search(r"github\.com[:/]([^/]+/[^/.]+)", remote_url)
    repo = m.group(1) if m else ""
    header = header_text(test_pk, prod_pk, tid, module, game, repo)
    if args.channel == "prod":
        public = (ROOT / "games/pokopia/swupd_key.h.in").read_text().replace("@PKP_REPOSITORY@", repo)
        require(hashlib.sha256(public.encode()).hexdigest() ==
                "fa0143e82739ecf467ad23023c598c0a18e8bf41913d4a21e7834fe957627d48",
                "Release repository or metadata mismatch")
        require(public.endswith(header.split("\n", 1)[1]), "Release key or profile mismatch")
        import sys
        sys.path.insert(0, str(ROOT / "scripts"))
        import o2n_payload
        o2n_payload.verify(ROOT / "build")
    write_header(STATE, header)
    staging = STATE / ("package-" + str(time.time_ns()))
    staging.mkdir()
    items = []
    for name in FILES:
        path = ROOT / "build" / name
        require(128 <= path.stat().st_size <= LIMIT, "Invalid input size")
        raw = path.read_bytes()
        if name == FILES[0]:
            require(raw[:4] == b"NSO0", "Expected runtime NSO")
            build_id = raw[64:72].hex()
        else:
            require(raw[16:20] == b"NRO0", "Expected settings NRO")
        (staging / name).write_bytes(raw)
        items.append(dict(name=name, size=len(raw), sha256=hashlib.sha256(raw).hexdigest()))
    commit = subprocess.check_output(["git", "-C", ROOT, "rev-parse", "HEAD"], text=True).strip()
    # The console deliberately accepts only this canonical, fixed-order JSON subset.
    meta = dict(schema=2, product="PKP2NX", channel=args.channel, title_id=tid,
                sequence=args.sequence, version=args.version, commit=commit,
                notes=args.notes, pc_required=bool(args.pc_reason), pc_reason=args.pc_reason or "",
                compatibility=dict(game=game, baseline=args.compatible_baseline or "unknown",
                                   pack="O2NSHPK1", module=module, **requirements(),
                                   side_files="review-v2"),
                runtime_build_id=build_id, files=items)
    msg = json.dumps(meta, separators=(",", ":")).encode()
    sig = sign(c, sk, msg)
    (staging / MANIFEST).write_bytes(msg)
    (staging / (MANIFEST + ".sig")).write_bytes(sig)
    verify(c, pk, msg, sig, staging)
    out_dir = STATE / ("release" if args.channel == "prod" else "package")
    if out_dir.exists():
        out_dir.rename(STATE / ("previous-" + str(time.time_ns())))
    staging.rename(out_dir)
    print("Verified", args.channel, "package", args.version, "build", build_id, "in", out_dir)
    if prod_pk:
        print("Production key fingerprint", prod_pk.hex()[:16])


if __name__ == "__main__":
    build()
