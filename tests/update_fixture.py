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
meta = json.loads((u.OUT / u.MANIFEST).read_bytes())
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
c = u.crypto()
sk, pk = u.pair(c, (u.STATE / "test.seed").read_bytes())
(dst / u.MANIFEST).write_bytes(msg)
(dst / (u.MANIFEST+".sig")).write_bytes(u.sign(c, sk, msg))

for n in range(10):
    folder = card / str(n) / "games/pokopia"
    folder.mkdir(parents=True)
    (folder / "game.ini").write_bytes(b"test-profile")
    real = json.loads((u.OUT / u.MANIFEST).read_bytes())
    original = [None if n == 7 else b"a"*128, b"current", None if n == 7 else b"legacy"]
    u.make_kit(card / f"kit{n}", c, sk, meta if n == 9 else real, b"test-profile", original)

    (folder / "shaders.pack").write_bytes(b"O2NSHPK1" + bytes(100))
    (folder / "shaders.sbuf").write_bytes(b"side-file")
    _, game, module = u.profile()
    u.reviewed_profile(card / str(n) / "updates", c, sk, meta if n == 9 else real,
                       folder, dict(game=game, module=module, **u.requirements()), card / f"kit{n}")
