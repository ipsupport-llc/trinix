"""Copy .git's raw bytes out of a stopped test image; no index rebuilding."""
from pathlib import Path
import subprocess
import sys

image, guest, destination = sys.argv[1:]
tfs = str(Path(__file__).resolve().parents[2] / 'out/tfs')


def copy(source, target, depth):
    if depth >= 64:
        raise RuntimeError('test repository nesting exceeds 64 directories')
    target.mkdir(parents=True, exist_ok=True)
    listing = subprocess.run([tfs, 'ls', image, source], check=True,
                             capture_output=True, text=True, timeout=20).stdout
    for row in listing.splitlines():
        inode, mode, size, name = row.split(maxsplit=3)
        if name in ('.', '..'):
            continue
        if '/' in name:
            raise RuntimeError('invalid directory entry')
        child = source + '/' + name
        if mode == '1':
            copy(child, target / name, depth + 1)
        else:
            subprocess.run([tfs, 'getb', image, child, str(target / name)],
                           check=True, stdout=subprocess.DEVNULL, timeout=20)


copy(guest, Path(destination), 0)
