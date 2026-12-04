"""tnn.py - the tnn module of Tryton for CPython (docs/TRYTON-TNN.md).

The reference for tests/ty: it reads the same TNN1 model files as
libtnn (os/lib/tnn.c) and gives the same integers, by another route.
libtnn takes 27 weights at a time with TDOT on packed trit planes; this
module unpacks weights and planes into one value per element and sums
those. Both are exact, and results wrap to a 27-trit word as the
machine's do. Errors raise what Tryton's runtime (os/lib/tylib.c)
reports.
"""

N = 27
M = 3 ** N
HALF = (M - 1) // 2
MAXLAYERS = 16


def _wrap(x):
    return (x + HALF) % M - HALF


def _cdiv(a, b):
    """C's division: truncates toward zero."""
    q = abs(a) // abs(b)
    return q if (a < 0) == (b < 0) else -q


def _trits(x):
    """The 27 balanced trits of x (wrapped to a word), lowest first."""
    x = _wrap(x)
    t = []
    for _ in range(N):
        r = x % 3
        if r == 2:
            r = -1
        t.append(r)
        x = (x - r) // 3
    return t


class _Layer:
    def __init__(self, rows, cols, words, w):
        self.rows, self.cols, self.words = rows, cols, words
        # per row: the positions (0 .. 27*words-1) of its +1 and -1 weights
        self.plus, self.minus = [], []
        for r in range(rows):
            p, m = [], []
            for c in range(words):
                for q, t in enumerate(_trits(w[r * words + c])):
                    if t > 0:
                        p.append(27 * c + q)
                    elif t < 0:
                        m.append(27 * c + q)
            self.plus.append(p)
            self.minus.append(m)


class Model:
    """A ternary network loaded from a TNN1 file: name, levels (activations
    are 0..levels between layers), planes (trit planes per activation),
    nlayers."""

    def __init__(self, name, levels, planes, layers):
        self.name, self.levels, self.planes = name, levels, planes
        self.nlayers = len(layers)
        self._layers = layers


def _num(w):
    s = w[1:] if w[:1] in ("+", "-") else w
    if not s.isdigit() or not s.isascii():
        raise ValueError
    return int(w)


def _tlm():
    """nn/trilm/tlm.py, the reference of libtnn's language models (needs numpy)"""
    import importlib.util
    import os
    import sys
    if "tlm" not in sys.modules:
        p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "nn", "trilm", "tlm.py")
        spec = importlib.util.spec_from_file_location("tlm", p)
        mod = importlib.util.module_from_spec(spec)
        sys.modules["tlm"] = mod
        spec.loader.exec_module(mod)
    return sys.modules["tlm"]


def load(path: str) -> Model:
    """Read a TNN1 model, checked as tnn_load checks it, or a TLM1
    language model (nn/trilm)."""
    with open(path, "rb") as f:
        head = f.read(8)
    if len(head) == 8 and _bct(head) == 3 ** 14 + 5:
        return _tlm().Model(path)
    with open(path) as f:
        words = f.read().split()
    try:
        it = iter(words)
        if next(it) != "TNN1":
            raise ValueError
        name = next(it)[:63]
        if next(it) != "levels":
            raise ValueError
        levels = _num(next(it))
        if next(it) != "planes":
            raise ValueError
        planes = _num(next(it))
        if next(it) != "layers":
            raise ValueError
        nl = _num(next(it))
        if not 1 <= nl <= MAXLAYERS or not 1 <= planes <= 27:
            raise ValueError
        layers = []
        for i in range(nl):
            if next(it) != "dense":
                raise ValueError
            rows, cols, nw = _num(next(it)), _num(next(it)), _num(next(it))
            if rows < 1 or cols < 1 or nw != (cols + 26) // 27:
                raise ValueError
            if i > 0 and cols != layers[-1].rows:
                raise ValueError
            w = [_wrap(_num(next(it))) for _ in range(rows * nw)]
            layers.append(_Layer(rows, cols, nw, w))
    except (StopIteration, ValueError):
        raise ValueError(f"load(): {path} is not a TNN1 model") from None
    return Model(name, levels, planes, layers)


def _bct(b):
    """a word from its 8 host bytes (tools/wio.h)"""
    w, x, p = int.from_bytes(b, "little"), 0, 1
    for i in range(27):
        c = (w >> (2 * i)) & 3
        x += p if c == 1 else -p if c == 2 else 0
        p *= 3
    return x


def _layer(m, i):
    if not isinstance(m, Model):
        raise TypeError("the model is a language model (TLM1), not TNN1 layers")
    if not 0 <= i < m.nlayers:
        raise IndexError("layer index out of range")
    return m._layers[i]


def planes(x: list[int], n: int) -> list[int]:
    """The n balanced-ternary trit planes of x, (len(x) + 26) // 27 words
    each: trit j of x[k] is trit k % 27 of word j * words + k // 27.
    Trits above the n-th are dropped."""
    if not 1 <= n <= 27:
        raise ValueError("planes(): the number of planes must be 1 to 27")
    nw = (len(x) + 26) // 27
    out = [0] * (n * nw)
    for k, v in enumerate(x):
        w, p = k // 27, 3 ** (k % 27)
        v = _wrap(v)
        j = 0
        while j < n and v:
            d = v % 3
            if d == 2:
                d = -1
            out[j * nw + w] += d * p
            v = (v - d) // 3
            j += 1
    return out


def dense(m: Model, i: int, p: list[int]) -> list[int]:
    """Layer i of m times the vector given as trit planes (planes())."""
    lay = _layer(m, i)
    nw = lay.words
    np = len(p) // nw
    if len(p) % nw or not 1 <= np <= 27:
        raise ValueError("dense(): the planes do not fit the layer (1 to 27 planes of its width)")
    xv = [0] * (27 * nw)
    for j in range(np):
        pj = 3 ** j
        for c in range(nw):
            for q, t in enumerate(_trits(p[j * nw + c])):
                if t:
                    xv[27 * c + q] += t * pj
    get = xv.__getitem__
    return [_wrap(sum(map(get, pl)) - sum(map(get, mi))) for pl, mi in zip(lay.plus, lay.minus)]


def requant(v: list[int], levels: int) -> list[int]:
    """A new list: ReLU, then v * levels / max, rounded (0..levels)."""
    r = [max(x, 0) for x in v]
    mx = max(r, default=0)
    if not mx:
        return [0] * len(r)
    return [_cdiv(_wrap(x * levels + mx // 2), mx) for x in r]


def argmax(xs: list[int]) -> int:
    """The index of the first largest element."""
    if not xs:
        raise ValueError("argmax() of an empty list")
    best = 0
    for i in range(1, len(xs)):
        if xs[i] > xs[best]:
            best = i
    return best


def forward(m: Model, x: list[int]) -> list[int]:
    """The whole model on input x: the logits of the last layer."""
    _layer(m, 0)
    if len(x) != m._layers[0].cols:
        raise ValueError("forward(): the input length differs from the model's")
    cur = list(x)
    for i in range(m.nlayers):
        acc = dense(m, i, planes(cur, m.planes))
        if i + 1 < m.nlayers:
            acc = requant(acc, m.levels)
        cur = acc
    return cur


def shape(m: Model, i: int) -> list[int]:
    """[rows, cols] of layer i."""
    lay = _layer(m, i)
    return [lay.rows, lay.cols]


# ---- language models (TLM1, nn/trilm): os/lib/tylm.c ----
def _lm(m, what):
    if isinstance(m, Model):
        raise TypeError(f"{what}(): the model is not a language model")
    return m


def _range(v, n, what):
    if not 0 <= v < n:
        raise IndexError(what)


def encode(m: Model, s: str) -> list[int]:
    """The token ids of s (GPT-NeoX byte-level BPE)."""
    return _lm(m, "encode").encode(s)


def piece(m: Model, tok: int) -> str:
    """The text of a token; a character split across tokens comes with the
    token that completes it."""
    _range(tok, _lm(m, "piece").vocab, "token out of range")
    return m.piece(tok)


def embed(m: Model, tok: int) -> None:
    """The model's state x = the embedding of tok."""
    _range(tok, _lm(m, "embed").vocab, "token out of range")
    m.embed(tok)


def attn(m: Model, l: int, pos: int) -> None:
    """x += the attention of layer l, the token at position pos (it goes
    into the KV cache there)."""
    _lm(m, "attn")
    _range(l, m.nlayers, "layer index out of range")
    _range(pos, m.ctx, "position out of range (0 to the model's ctx - 1)")
    m.attn(l, pos)


def mlp(m: Model, l: int) -> None:
    """x += the MLP of layer l."""
    _range(l, _lm(m, "mlp").nlayers, "layer index out of range")
    m.mlp(l)


def head(m: Model) -> int:
    """The logits of x (kept in the model); the index of the largest."""
    return _lm(m, "head").head()


def logit(m: Model, i: int) -> int:
    """Logit i of the last head(), in units of 3^-9."""
    _range(i, _lm(m, "logit").vocab, "logit index out of range")
    return int(m.logits[i])


def set_logit(m: Model, i: int, v: int) -> None:
    """Change logit i of the last head() before sample() (penalties)."""
    _range(i, _lm(m, "set_logit").vocab, "logit index out of range")
    m.logits[i] = v


def cdf(m: Model, tok: int) -> list[int]:
    """[cum, freq, total] of tok under the last head(): the integer
    softmax of the logits for arithmetic coding (tlz)."""
    _range(tok, _lm(m, "cdf").vocab, "token out of range")
    return m.cdf(tok)


def findcdf(m: Model, cum: int) -> list[int]:
    """[tok, cum, freq, total]: the token whose interval holds cum
    (0 to totalfreq(m) - 1) under the last head()."""
    _lm(m, "findcdf")
    if not 0 <= cum < m.totalfreq():
        raise IndexError("cumulative frequency out of range")
    return m.findcdf(cum)


def totalfreq(m: Model) -> int:
    """The total of the frequencies cdf() gives under the last head()."""
    return _lm(m, "totalfreq").totalfreq()


def modelid(m: Model) -> int:
    """A fingerprint of the loaded model, the same on both sides."""
    return _lm(m, "modelid").modelid()


def sample(m: Model, temp: int, r: int) -> int:
    """A token drawn from the last logits at temperature temp/1000 with
    the random number r >= 0; temp <= 0: the largest."""
    _lm(m, "sample")
    if r < 0:
        raise ValueError("sample(): the random number must be >= 0")
    return m.sample(temp, r)


def slots(m: Model, n: int, ctx: int) -> None:
    """The KV cache as n sequences of ctx positions each (m.ctx becomes
    ctx), all empty, slot 0 in use."""
    _lm(m, "slots")
    if n < 1:
        raise ValueError("slots(): the number of slots must be at least 1")
    if not 1 <= ctx <= m.ctx0:
        raise ValueError("slots(): ctx must be 1 to the model's context")
    m.slots(n, ctx)


def use_slot(m: Model, i: int) -> None:
    """attn() and piece() work on slot i (its keys and values, its
    partial UTF-8 character)."""
    _range(i, len(_lm(m, "use_slot").kvs), "slot index out of range")
    m.use_slot(i)


# the language-model functions are not in __all__: `from tnn import *`
# does not bring them (programs use names like head for their own data)
__all__ = ["load", "forward", "argmax", "planes", "dense", "requant", "shape", "Model"]
