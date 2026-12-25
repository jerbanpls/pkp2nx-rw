"""Detect mixed or incomplete builds. These checksums do not authorize updates."""
import hashlib
import json
from pathlib import Path
import sys

NAMES = ("pkp2nx-game.nso", "PKP2NX.nro", "PKP2NX-Rescue.nro")
INDEX = "switch-files.json"


def inventory(folder):
    result = {}
    for name in NAMES:
        path = folder / name
        if path.is_symlink() or not path.is_file():
            raise ValueError("Missing Switch file " + name)
        data = path.read_bytes()
        markers = {NAMES[0]: (b"NSO0",), NAMES[1]: (b"Check for update", b"Send logs to developer"),
                   NAMES[2]: (b"Go back to the previous version?",)}
        if (data[:4] != b"NSO0" if name == NAMES[0] else data[16:20] != b"NRO0") or any(
                marker not in data for marker in markers[name]):
            raise ValueError("Invalid or incomplete Switch file " + name)
        result[name] = hashlib.sha256(data).hexdigest()
    return result


def verify(folder):
    if inventory(folder) != json.loads((folder / INDEX).read_text()):
        raise ValueError("Mixed Switch builds. Rebuild or fetch the complete toolkit.")


if __name__ == "__main__":
    root = Path(sys.argv[1])
    (root / INDEX).write_text(json.dumps(inventory(root), indent=2) + "\n")
