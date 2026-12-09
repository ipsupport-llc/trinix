"""Check that lease renewal and release take the expected paths on the wire."""
from pathlib import Path
import sys

# Reuse the bounded capture reader from the IPv4 suite.
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "inet"))
from wire import frames, word

ZERO = bytes(4)
GUEST = bytes((10, 0, 2, 15))
SERVER = bytes((10, 0, 2, 2))
BROADCAST = b"\xff" * 4

expected = [
    (1, ZERO, BROADCAST, ZERO),
    (2, SERVER, BROADCAST, ZERO),
    (3, ZERO, BROADCAST, ZERO),
    (5, SERVER, BROADCAST, ZERO),
    (3, GUEST, SERVER, GUEST),
    (5, SERVER, GUEST, ZERO),
    (3, GUEST, BROADCAST, GUEST),
    (5, SERVER, GUEST, ZERO),
    (7, GUEST, SERVER, GUEST),
]
seen = []
for _, ip in frames(sys.argv[1]):
    h = (ip[0] & 15) * 4
    if ip[9] != 17 or {word(ip, h), word(ip, h + 2)} != {67, 68}:
        continue
    msg = ip[h + 8:]
    assert msg[236:242] == b"\x63\x82\x53\x63\x35\x01"
    seen.append((msg[242], ip[12:16], ip[16:20], msg[12:16]))

# Retransmits and extra renewals are allowed under host scheduling delays.
i = 0
for message in seen:
    if message == expected[i]:
        i += 1
        if i == len(expected):
            break
assert i == len(expected), seen
