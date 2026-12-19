"""Tiny signed, non-executable files to make exhaustive restart tests fast."""
import hashlib
import importlib.util
import json
from pathlib import Path
import sys

spec = importlib.util.spec_from_file_location("builder",
    Path(__file__).resolve().parents[1] / "scripts/build-switch-update.py")
u = importlib.util.module_from_spec(spec)
spec.loader.exec_module(u)
card = Path(sys.argv[1])
dst = card / "mini"
dst.mkdir()
# Ephemeral signing material. No dependency on a real package or signing state.
import secrets
u.STATE = card.parent
c = u.crypto()
sk, pk = u.pair(c, secrets.token_bytes(32))
tid, game, module = u.profile()
header = u.header_text(bytes(32), pk, tid, module, game, "example/pkp2nx-rw")
(u.STATE / "swupd_key.h").write_text("#define PKP_RELEASE_ONLY 1\n" + header.split("\n", 1)[1])
req = dict(compiler="1"*64, npdm="2"*64, nacp="3"*64)
u.requirements = lambda: req
meta = dict(schema=2, product="PKP2NX", channel="prod", title_id=tid,
            sequence=42, version="PKP1.1", commit="a"*40, notes="Fixture",
            pc_required=False, pc_reason="",
            compatibility=dict(game=game, baseline="local-v1", pack="O2NSHPK1",
                               module=module, **req, side_files="review-v2"),
            runtime_build_id="0123456789abcdef", files=[dict(name=f) for f in u.FILES])
for i, item in enumerate(meta["files"]):
    data = bytearray(192)
    if i:
        data[16:20] = b"NRO0"
    else:
        data[:4] = b"NSO0"
        data[64:72] = bytes.fromhex(meta["runtime_build_id"])
    (dst / item["name"]).write_bytes(data)
    item.update(size=len(data), sha256=hashlib.sha256(data).hexdigest())
msg = json.dumps(meta, separators=(",", ":")).encode()
(dst / u.MANIFEST).write_bytes(msg)
(dst / (u.MANIFEST+".sig")).write_bytes(u.sign(c, sk, msg))


def release(name, sequence, build, fill, compiler):
    """Further releases for console-provisioned updates (mini2, mini3)."""
    out = card / name
    out.mkdir()
    m = json.loads(msg)
    m.update(sequence=sequence, version="PKP1.%d" % sequence, runtime_build_id=build)
    m["compatibility"]["compiler"] = compiler
    for i, item in enumerate(m["files"]):
        data = bytearray([fill]) * 200
        if i:
            data[16:20] = b"NRO0"
        else:
            data[:4] = b"NSO0"
            data[64:72] = bytes.fromhex(build)
        (out / item["name"]).write_bytes(data)
        item.update(size=len(data), sha256=hashlib.sha256(data).hexdigest())
    body = json.dumps(m, separators=(",", ":")).encode()
    (out / u.MANIFEST).write_bytes(body)
    (out / (u.MANIFEST+".sig")).write_bytes(u.sign(c, sk, body))


release("mini2", 43, "1111111111111111", 0x62, req["compiler"])
release("mini3", 44, "2222222222222222", 0x63, "9"*64)
# Older than the /switch/pkp2nx folder (update.cpp firstNewFolderSequence).
release("mini-old", 2, "3333333333333333", 0x64, req["compiler"])
# A console never set up by the PC: the game's files, no updates/, no kit.
plain = card / "plain/games/pokopia"
plain.mkdir(parents=True)
(plain / "game.ini").write_bytes(b"test-profile")
(plain / "shaders.pack").write_bytes(b"O2NSHPK1" + bytes(100))

for n in range(10):
    folder = card / str(n) / "games/pokopia"
    folder.mkdir(parents=True)
    (folder / "game.ini").write_bytes(b"test-profile")
    original = [None if n == 7 else b"a"*128, b"current", None if n == 7 else b"legacy"]
    u.make_kit(card / f"kit{n}", c, sk, meta, b"test-profile", original)

    (folder / "shaders.pack").write_bytes(b"O2NSHPK1" + bytes(100))
    (folder / "shaders.sbuf").write_bytes(b"side-file")
    _, game, module = u.profile()
    u.reviewed_profile(card / str(n) / "updates", c, sk, meta,
                       folder, dict(game=game, module=module, **u.requirements()), card / f"kit{n}")
