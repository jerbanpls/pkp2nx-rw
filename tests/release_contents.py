"""Inspect the actual unpacked Switch payload, including linked UI features."""
from pathlib import Path
import sys

def check(root):
    settings = root / 'PKP2NX.nro'
    data = settings.read_bytes()
    missing = [s.decode() for s in (b'Check for Update', b'Send Logs to Developer') if s not in data]
    rescue = root / 'PKP2NX-Rescue.nro'
    if not rescue.is_file() or b'Go back to the previous version?' not in rescue.read_bytes():
        missing.append(rescue.name)
    if missing:
        raise ValueError('Missing ' + ', '.join(missing))

if __name__ == '__main__':
    check(Path(sys.argv[1]))
