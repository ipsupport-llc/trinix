"""tryton.py - the tryton module for CPython (docs/TRYTON.md, TRYTON-LIB.md):
the ternary builtins, base 27 and the byte view.

The reference for tests/ty: each function works digit by digit on the
27 balanced trits of a trivm word, as the machine's instructions do
(emulator/src/trivm/cpu.c: tritwise, tsum, tdot, tshift).
"""

N = 27
HALF = (3 ** N - 1) // 2


def _trits(x):
    """The 27 balanced trits of x (wrapped to a word), lowest first."""
    x = (x + HALF) % 3 ** N - HALF
    t = []
    for _ in range(N):
        r = x % 3
        if r == 2:
            r = -1
        t.append(r)
        x = (x - r) // 3
    return t


def _word(t):
    v = 0
    for d in reversed(t):
        v = v * 3 + d
    return v


def tsum(x: int) -> int:
    return sum(_trits(x))


def tdot(a: int, b: int) -> int:
    return sum(p * q for p, q in zip(_trits(a), _trits(b)))


def tmul(a: int, b: int) -> int:
    return _word([p * q for p, q in zip(_trits(a), _trits(b))])


def tmin(a: int, b: int) -> int:
    return _word([min(p, q) for p, q in zip(_trits(a), _trits(b))])


def tmax(a: int, b: int) -> int:
    return _word([max(p, q) for p, q in zip(_trits(a), _trits(b))])


def tshl(x: int, n: int) -> int:
    t = _trits(x)
    return _word([t[i - n] if 0 <= i - n < N else 0 for i in range(N)])



# ---- trinix's own helpers (docs/TRYTON-LIB.md): the same results as the
# runtime's (os/lib/tybytes.c, tyfile.c)

B27 = "0123456789bcdfghjkmnprtvwxy"


def _b27width(n):
    """The base-27 digits of the largest number of n bytes."""
    m, w = 256 ** n - 1, 0
    while m:
        m //= 27
        w += 1
    return w


def b27encode(b: bytes) -> str:
    """b as one big-endian number in base 27, at the fixed width of its length."""
    v = int.from_bytes(b, "big")
    out = []
    for _ in range(_b27width(len(b))):
        v, d = divmod(v, 27)
        out.append(B27[d])
    return "".join(reversed(out))


def b27decode(s: str) -> bytes:
    n = 0
    while _b27width(n) < len(s):
        n += 1
    if _b27width(n) != len(s):
        raise ValueError("b27decode(): a length that b27encode does not give")
    v = 0
    for c in s:
        d = B27.find(c.lower()) if "A" <= c <= "Z" or c in B27 else -1
        if d < 0:
            raise ValueError(f"b27decode(): {c!r} is not a base-27 digit")
        v = v * 27 + d
        if v >= 256 ** n:
            raise ValueError("b27decode(): the value does not fit the length")
    return v.to_bytes(n, "big")


def tbytes_read(path: str) -> bytes:
    """A file's byte view: on a binary machine, its bytes."""
    with open(path, "rb") as f:
        return f.read()


def tbytes_write(path: str, data: bytes) -> None:
    with open(path, "wb") as f:
        f.write(data)


def monotonic_ms() -> int:
    import time
    return time.monotonic_ns() // 1000000


def sleep_ms(ms: int) -> None:
    if ms < 0:
        raise ValueError("sleep length must be non-negative")
    import time
    time.sleep(ms / 1000)


def ed25519_verify(pub: bytes, sig: bytes, msg: bytes) -> bool:
    """Is sig an Ed25519 signature of msg by the key pub? (pkg/ed25519.py)"""
    import os
    import sys
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "pkg"))
    import ed25519
    return ed25519.verify(pub, sig, msg)


TERNARY = ["tsum", "tdot", "tmul", "tmin", "tmax", "tshl"]
__all__ = TERNARY + ["b27encode", "b27decode", "tbytes_read", "tbytes_write", "ed25519_verify", "monotonic_ms", "sleep_ms"]
