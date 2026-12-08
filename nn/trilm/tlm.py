"""tlm.py - the TLM1 model file and the integer reference of TriLM in trinix.

This is the host side of libtnn's language-model part (os/lib/tlm.c):
the same integers, computed with numpy instead of TDOT. Every operation
is defined on integers only (nn/README.md lists them), so trinix
and this file give the same logits, bit for bit.

The file is a stream of 27-trit words; on the host (and in trinix on
a byte machine: its loader reads the same bytes) each word is a
little-endian u64 of BCT trits (tools/wio.h), inside trinix on trivm
3 trytes.
"""
import math
import numpy as np

MAGIC = 3 ** 14 + 5            # tools/wio.h: TRX 3^14, TOB3 +3, TLIB +4
VERSION = 1
HDR = 64                       # header words
WMAX = (3 ** 27 - 1) // 2      # the largest word
TFLO, TFHI = 3 ** 12, 3 ** 13  # a scale's mantissa is in [TFLO, TFHI)
XU, AU, FU, ZU, EU, CU, LU = 10, 7, 10, 6, 12, 12, 9   # fixed-point units, 3^-k
NEXP = 16                      # exp(-k) for k < NEXP; beyond it is 0
TQ = 9841                      # embedding values: one tryte


# ---- words on the host ----
def to_bct(v):
    """int64 array of balanced words -> uint64 BCT codes."""
    v = np.asarray(v, dtype=np.int64).copy()
    assert np.abs(v).max(initial=0) <= WMAX
    out = np.zeros(v.shape, dtype=np.uint64)
    for i in range(27):
        r = v % 3
        d = np.where(r == 2, -1, r)
        code = np.where(d == 1, 1, np.where(d == -1, 2, 0)).astype(np.uint64)
        out |= code << np.uint64(2 * i)
        v = (v - d) // 3
    return out


def from_bct(u):
    u = np.asarray(u, dtype=np.uint64)
    x = np.zeros(u.shape, dtype=np.int64)
    p = 1
    for i in range(27):
        c = (u >> np.uint64(2 * i)) & np.uint64(3)
        x += np.where(c == 1, p, np.where(c == 2, -p, 0))
        p *= 3
    return x


def pack_trits(t):
    """rows x cols of trits (-1, 0, 1) -> rows x ceil(cols/27) words."""
    t = np.asarray(t, dtype=np.int64)
    rows, cols = t.shape
    nw = (cols + 26) // 27
    pad = np.zeros((rows, nw * 27), dtype=np.int64)
    pad[:, :cols] = t
    pw = 3 ** np.arange(27, dtype=np.int64)
    return (pad.reshape(rows, nw, 27) * pw).sum(2)


def unpack_trits(w, cols):
    w = np.asarray(w, dtype=np.int64)
    out = np.zeros(w.shape + (27,), dtype=np.int64)
    for i in range(27):
        r = w % 3
        d = np.where(r == 2, -1, r)
        out[..., i] = d
        w = (w - d) // 3
    return out.reshape(w.shape[:-1] + (-1,))[..., :cols]


def pack_trytes(t):
    """n tryte values -> ceil(n/3) words, value j at tryte j % 3 of word j // 3."""
    t = np.asarray(t, dtype=np.int64)
    n = len(t)
    pad = np.zeros((n + 2) // 3 * 3, dtype=np.int64)
    pad[:n] = t
    pad = pad.reshape(-1, 3)
    return pad[:, 0] + pad[:, 1] * 19683 + pad[:, 2] * 19683 ** 2


def unpack_trytes(w, n):
    w = np.asarray(w, dtype=np.int64)
    out = np.zeros((len(w), 3), dtype=np.int64)
    for i in range(3):
        r = (w + 9841) % 19683 - 9841
        out[:, i] = r
        w = (w - r) // 19683
    return out.reshape(-1)[:n]


# ---- integer helpers: the same in os/lib/tlm.c ----
def chk(v):
    """every value a word holds: numpy does not wrap at 3^27, trinix would"""
    m = np.abs(np.asarray(v)).max(initial=0)
    assert m <= WMAX, f"overflow: {m}"
    return v


def rsh(v, k):
    """round(v / 3^k), to nearest (k > 0: drop k balanced trits; k <= 0: times 3^-k)"""
    if k <= 0:
        return chk(v * 3 ** -k)
    p = 3 ** k
    return (v + (p - 1) // 2) // p


def rdiv(a, b):
    """round(a / b) for b > 0, halves away from zero"""
    chk(2 * a)
    if isinstance(a, np.ndarray):
        return np.where(a >= 0, (2 * a + b) // (2 * b), -((-2 * a + b) // (2 * b)))
    return (2 * a + b) // (2 * b) if a >= 0 else -((-2 * a + b) // (2 * b))


def tf_norm(m, e):
    """a scale m * 3^e (m >= 0) with m in [3^12, 3^13), or (0, 0)"""
    if m == 0:
        return (0, 0)
    k = 0
    while m >= 3 ** (13 + k):
        k += 1
    if k:
        m, e = rsh(m, k), e + k
        if m == TFHI:
            m, e = TFLO, e + 1
    while m < TFLO:
        m, e = m * 3, e - 1
    return (m, e)


def tf_mul(a, b):
    return tf_norm(chk(a[0] * b[0]), a[1] + b[1])


def norm_to(v, lo):
    """(v', k): v' = round(v / 3^k) in [3^lo, 3^(lo+1)], v >= 1"""
    k = 0
    while v >= 3 ** (lo + 1 + k):
        k += 1
    if k:
        return rsh(v, k), k
    while v * 3 ** -k < 3 ** lo:
        k -= 1
    return v * 3 ** -k, k


def tf_div(a, b):
    """the scale a / b, a, b >= 1"""
    an, ka = norm_to(a, 24)
    bn, kb = norm_to(b, 11)
    return tf_norm(rdiv(an, bn), ka - kb)


def tf_float(x):
    """a float scale as (m, e), on the host only (the converter)"""
    if x == 0:
        return (0, 0)
    e = math.floor(math.log(x, 3)) - 12
    m = round(x / 3.0 ** e)
    while m >= TFHI:
        e += 1
        m = round(x / 3.0 ** e)
    while m < TFLO:
        e -= 1
        m = round(x / 3.0 ** e)
    return (m, e)


def tf_value(t):
    return t[0] * 3.0 ** t[1]


def scale(v, t, eo):
    """round(v * t * 3^eo) for each element: v shifted below 3^13 first"""
    v = np.asarray(v, dtype=np.int64)
    if t[0] == 0:
        return np.zeros_like(v)
    a = np.abs(v)
    k = np.zeros(v.shape, dtype=np.int64)
    for j in range(1, 15):
        k += a >= 3 ** (12 + j)
    out = np.empty_like(v)
    for kk in np.unique(k):
        sel = k == kk
        p = chk(rsh(v[sel], int(kk)) * t[0])
        f = t[1] + eo + int(kk)
        out[sel] = rsh(p, -f)
    return out


def tf_norm_v(m, e):
    """tf_norm of each element, m >= 3^12 (a product of two mantissas)"""
    k = np.zeros(m.shape, dtype=np.int64)
    for j in range(1, 15):
        k += m >= 3 ** (12 + j)
    out = np.empty_like(m)
    for kk in np.unique(k):
        sel = k == kk
        out[sel] = rsh(m[sel], int(kk))
    e = e + k
    top = out == TFHI
    return np.where(top, TFLO, out), np.where(top, e + 1, e)


def scale_v(v, m, e, eo):
    """scale() with a scale per element (m > 0)"""
    a = np.abs(v)
    k = np.zeros(v.shape, dtype=np.int64)
    for j in range(1, 15):
        k += a >= 3 ** (12 + j)
    out = np.empty_like(v)
    f = e + eo + k
    for kk in np.unique(k):
        for ff in np.unique(f[k == kk]):
            sel = (k == kk) & (f == ff)
            out[sel] = rsh(chk(rsh(v[sel], int(kk)) * m[sel]), -int(ff))
    return out


def quant(v, qmax):
    """per-vector absmax quantization to -qmax..qmax: (q, step), v ~ q * step"""
    v = np.asarray(v, dtype=np.int64)
    mx = int(np.abs(v).max(initial=0))
    if mx == 0:
        return np.zeros_like(v), (0, 0)
    s = 0
    while mx >= 3 ** (19 + s):
        s += 1
    vs, mxs = rsh(v, s), rsh(mx, s)
    q = rdiv(qmax * vs, mxs)
    m, e = tf_div(mxs, qmax)
    return q, (m, e + s)


def norm_quant(x, g, G, qmax):
    """RMSNorm(x) * g, quantized: (q, step) with y ~ q * step (real units)"""
    mx = int(np.abs(x).max(initial=0))
    if mx == 0:
        return np.zeros_like(x), (0, 0)
    xs, k = norm_to(mx, 9)
    xs = rsh(x, k)
    ss = chk(int((xs * xs).sum()))
    r = math.isqrt(rdiv(ss, len(x)) * 729)
    q, st = quant(chk(xs * g), qmax)
    m, e = tf_mul(st, tf_div(1, r))
    return q, (m, e + 3 - G)


class Exp:
    def __init__(self, eh, el):
        self.eh, self.el = np.asarray(eh), np.asarray(el)

    def __call__(self, u):
        """exp(-u / 3^6) in units of 3^-12, u >= 0 (an array)"""
        u = np.asarray(u, dtype=np.int64)
        hi, lo = u // 729, u % 729
        ok = hi < len(self.eh)
        hi = np.where(ok, hi, 0)
        return np.where(ok, rsh(self.eh[hi] * self.el[lo], 12), 0)


def tables(ctx, hdim, theta):
    eh = [round(math.exp(-k) * 3 ** EU) for k in range(NEXP)]
    el = [round(math.exp(-j / 729) * 3 ** EU) for j in range(729)]
    inv = theta ** (-np.arange(0, hdim, 2, dtype=np.float64) / hdim)
    ang = np.arange(ctx, dtype=np.float64)[:, None] * inv[None, :]
    cos = np.round(np.cos(ang) * 3 ** CU).astype(np.int64)
    sin = np.round(np.sin(ang) * 3 ** CU).astype(np.int64)
    return eh, el, cos, sin


# ---- the model ----
class Reader:
    """sequential reads of words from a TLM1 file on the host"""

    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        self.pos = 0

    def seek(self, w):
        self.f.seek(8 * w)
        self.pos = w

    def words(self, n):
        b = self.f.read(8 * n)
        assert len(b) == 8 * n, f"{self.path}: short file"
        self.pos += n
        return from_bct(np.frombuffer(b, dtype="<u8"))

    def word(self):
        return int(self.words(1)[0])


class Mat:
    """a ternary matrix: sW * T, T in {-1, 0, +1}"""

    def __init__(self, r):
        self.tf = (r.word(), r.word())
        self.rows, self.cols = r.word(), r.word()
        nw = (self.cols + 26) // 27
        w = r.words(self.rows * nw).reshape(self.rows, nw)
        self.t = unpack_trits(w, self.cols).astype(np.float32)

    def dot(self, q):
        """exact: |partial sums| <= 364 * 1280 < 2^24"""
        return (self.t @ q.astype(np.float32)).astype(np.int64)


class Model:
    def __init__(self, path):
        r = Reader(path)
        h = r.words(HDR)
        if h[0] != MAGIC or h[1] != VERSION:
            raise ValueError(f"load(): {path} is not a TLM1 model")
        (self.dim, self.nlayers, self.nheads, self.hdim, self.ffn, self.vocab, self.ctx,
         self.aplanes, self.hplanes, nexp, self.eos, self.ntok, self.nmerge) = map(int, h[2:15])
        off = [int(x) for x in h[16:23]]
        self.name = "".join(chr(c) for c in h[32:64] if c > 0)
        self.qmax = (3 ** self.aplanes - 1) // 2
        self.levels, self.planes = self.qmax, self.aplanes      # as a tnn.Model has them
        r.seek(off[0])
        self.exp = Exp(r.words(nexp), r.words(729))
        half = self.hdim // 2
        self.cos = r.words(self.ctx * half).reshape(self.ctx, half)
        self.sin = r.words(self.ctx * half).reshape(self.ctx, half)
        r.seek(off[1])
        self.layers = []
        for _ in range(self.nlayers):
            g1 = (r.word(), r.words(self.dim))
            g2 = (r.word(), r.words(self.dim))
            mats = [Mat(r) for _ in range(7)]
            self.layers.append((g1, g2, mats))
        r.seek(off[2])
        self.gf = (r.word(), r.words(self.dim))
        r.seek(off[3])
        nw = (self.dim + 26) // 27
        self.htf = r.words(2 * self.vocab).reshape(self.vocab, 2)
        hq = np.zeros((self.vocab, self.dim), dtype=np.int64)
        for i in range(self.hplanes):
            hq += unpack_trits(r.words(self.vocab * nw).reshape(self.vocab, nw), self.dim) * 3 ** i
        self.hq = hq.astype(np.float32)
        self.off_emb = off[4]
        self.erow = 2 + (self.dim + 2) // 3
        r.seek(off[5])
        tl = r.words(self.ntok + 1)
        tb = bytes(unpack_trytes(r.words((int(tl[-1]) + 2) // 3), int(tl[-1])).astype(np.uint8))
        self.tok_bytes = [tb[tl[i]:tl[i + 1]] for i in range(self.ntok)]
        mg = r.words(3 * self.nmerge).reshape(-1, 3)
        self.merges = {(int(a), int(b)): (i, int(c)) for i, (a, b, c) in enumerate(mg)}
        self.cclass = unpack_trytes(r.words((9842 + 2) // 3), 9842)
        self.added = set(int(x) for x in r.words(r.word()))
        self.reader = r
        self.ctx0 = self.ctx
        self.slots(1, self.ctx)
        self.x = np.zeros(self.dim, np.int64)
        self.logits = np.zeros(self.vocab, np.int64)

    def slots(self, n, ctx):
        """the KV cache as n sequences (slots) of ctx positions, all empty;
        each slot also has its own UTF-8 decoder state for piece()"""
        self.ctx = ctx
        self.kvs = [[(np.zeros((ctx, self.dim), np.int64), np.zeros((ctx, self.dim), np.int64))
                     for _ in range(self.nlayers)] for _ in range(n)]
        self.utfs = [[0, 0] for _ in range(n)]
        self.slot = 0
        self.kv = self.kvs[0]
        self.utf = self.utfs[0]            # the UTF-8 decoder: code point so far, bytes still to come

    def use_slot(self, i):
        """attn() and piece() work on slot i from now on"""
        self.utfs[self.slot] = self.utf
        self.slot = i
        self.kv = self.kvs[i]
        self.utf = self.utfs[i]

    # -- one token through the network: embed, attn and mlp per layer, head --
    def embed(self, tok):
        if not 0 <= tok < self.vocab:
            raise IndexError("embed(): token out of range")
        self.reader.seek(self.off_emb + tok * self.erow)
        w = self.reader.words(self.erow)
        e = unpack_trytes(w[2:], self.dim)
        self.x = scale(e, (int(w[0]), int(w[1])), XU)

    def attn(self, l, pos):
        if not 0 <= pos < self.ctx:
            raise IndexError("attn(): position out of range (the model's ctx)")
        (G, g), _, (wq, wk, wv, wo, _, _, _) = self.layers[l]
        q8, sy = norm_quant(self.x, g, G, self.qmax)
        q = scale(wq.dot(q8), tf_mul(wq.tf, sy), AU)
        k = scale(wk.dot(q8), tf_mul(wk.tf, sy), AU)
        v = scale(wv.dot(q8), tf_mul(wv.tf, sy), AU)
        H, D, half = self.nheads, self.hdim, self.hdim // 2
        c, s = self.cos[pos], self.sin[pos]

        def rope(a):
            a = a.reshape(H, D)
            lo, hi = a[:, :half], a[:, half:]
            return np.concatenate([rsh(chk(lo * c - hi * s), CU), rsh(chk(hi * c + lo * s), CU)], 1)
        q, k = rope(q), rope(k)
        kc, vc = self.kv[l]
        kc[pos], vc[pos] = k.reshape(-1), v
        o = np.zeros((H, D), np.int64)
        for h in range(H):
            K = kc[:pos + 1, h * D:(h + 1) * D]
            V = vc[:pos + 1, h * D:(h + 1) * D]
            d = chk(K @ q[h])
            z = rdiv(d, 8 * 3 ** (2 * AU - ZU))
            e = self.exp(z.max() - z)
            p = rdiv(e * 3 ** EU, int(e.sum()))
            o[h] = rsh(chk(p @ V), EU)
        o8, so = quant(o.reshape(-1), self.qmax)
        so = (so[0], so[1] - AU)
        self.x = chk(self.x + scale(wo.dot(o8), tf_mul(wo.tf, so), XU))

    def mlp(self, l):
        _, (G, g), (_, _, _, _, wg, wu, wd) = self.layers[l]
        q8, sy = norm_quant(self.x, g, G, self.qmax)
        gt = scale(wg.dot(q8), tf_mul(wg.tf, sy), FU)
        up = scale(wu.dot(q8), tf_mul(wu.tf, sy), FU)
        sp = rdiv(3 ** (2 * EU), 3 ** EU + self.exp(rsh(np.abs(gt), FU - ZU)))
        sig = np.where(gt >= 0, sp, 3 ** EU - sp)
        h = chk(rsh(gt * sig, EU) * up)
        h8, sh = quant(h, self.qmax)
        sh = (sh[0], sh[1] - 2 * FU)
        self.x = chk(self.x + scale(wd.dot(h8), tf_mul(wd.tf, sh), XU))

    def head(self):
        G, g = self.gf
        q8, sy = norm_quant(self.x, g, G, self.qmax)
        acc = (self.hq @ q8.astype(np.float32)).astype(np.int64)
        m, e = tf_norm_v(chk(self.htf[:, 0] * sy[0]), self.htf[:, 1] + sy[1])
        self.logits = scale_v(acc, m, e, LU)
        out = self.logits
        return int(np.argmax(out))

    # -- the CDF of the last logits, for arithmetic coding (tlz) --
    def _freqs(self):
        """freq[i] = 1 + exp(-(lmax - l[i])) * 3^14 // S, S the exp sum:
        an integer softmax (the exp of sample() at temperature 1,
        u = round((lmax - l) / 3^3) since logits are in units of 3^-9
        and the table's argument in 3^-6), scaled so the total is
        between vocab and vocab + 3^14; every token keeps freq >= 1"""
        lg = self.logits
        e = self.exp(rdiv(int(lg.max()) - lg, 27))
        return 1 + e * 3 ** 14 // int(e.sum())

    def cdf(self, tok):
        """[cum, freq, total] of token tok under the last logits"""
        f = self._freqs()
        return [int(f[:tok].sum()), int(f[tok]), int(f.sum())]

    def findcdf(self, cum):
        """[tok, cum, freq, total]: the token whose interval holds cum"""
        f = self._freqs()
        c = np.cumsum(f)
        tok = int(np.searchsorted(c, cum, side="right"))
        return [tok, int(c[tok] - f[tok]), int(f[tok]), int(c[-1])]

    def totalfreq(self):
        return int(self._freqs().sum())

    def modelid(self):
        """a fingerprint of the loaded model (what load() read from the
        file: header, tables, final norm, head scales, layer scales),
        modulo 3^20; the same in os/lib/tlm.c"""
        mod = 3 ** 20
        h = 0

        def mix(v):
            nonlocal h
            h = (h * 257 + int(v) % mod + 1) % mod

        for v in (self.dim, self.nlayers, self.nheads, self.hdim, self.ffn,
                  self.vocab, self.ctx0, self.aplanes, self.hplanes,
                  len(self.exp.eh), self.eos, self.ntok, self.nmerge):
            mix(v)
        for v in self.exp.eh:
            mix(v)
        for v in self.exp.el:
            mix(v)
        mix(self.gf[0])
        for v in self.gf[1]:
            mix(v)
        for v in self.htf.reshape(-1):
            mix(v)
        for (G1, _), (G2, _), mats in self.layers:
            mix(G1)
            mix(G2)
            for a in mats:
                mix(a.tf[0])
                mix(a.tf[1])
                mix(a.rows)
                mix(a.cols)
        mix(sum(len(t) for t in self.tok_bytes))
        mix(len(self.added))
        return h

    def sample(self, temp, rnd):
        """temp in thousandths; rnd >= 0 picks the token, 0 <= temp: argmax"""
        lg = self.logits
        if temp <= 0:
            return int(np.argmax(lg))
        u = rdiv(chk((int(lg.max()) - lg) * 1000), temp * 3 ** (LU - ZU))
        e = self.exp(u)
        t = rnd % int(e.sum())
        return int(np.searchsorted(np.cumsum(e), t, side="right"))

    # -- the tokenizer: GPT-NeoX byte-level BPE --
    def _cls(self, c):
        """0 other, 1 letter, 2 number, 3 white space (code points above 9841: letters)"""
        return int(self.cclass[c]) if c < len(self.cclass) else 1

    def _words(self, s):
        """GPT-2's pre-tokenizer regex, by hand:
        's|'t|'re|'ve|'m|'ll|'d| ?L+| ?N+| ?[^sLN]+|s+(?!S)|s+"""
        out, i, n = [], 0, len(s)
        cl = [self._cls(ord(c)) for c in s]
        while i < n:
            j = i
            if s[i] == "'" and i + 1 < n and s[i + 1] in "stmd":
                j = i + 2
            elif s[i] == "'" and s[i + 1:i + 3] in ("re", "ve", "ll"):
                j = i + 3
            else:
                k = i + 1 if s[i] == " " and i + 1 < n and cl[i + 1] != 3 else i
                c = cl[k]
                if c != 3:
                    j = k
                    while j < n and cl[j] == c:
                        j += 1
                else:
                    while j < n and cl[j] == 3:
                        j += 1
                    if j < n and j - i > 1:
                        j -= 1
            out.append(s[i:j])
            i = j
        return out

    def _bpe(self, b):
        ids = [self.byte_id[c] for c in b]
        while len(ids) > 1:
            best, at = None, -1
            for i in range(len(ids) - 1):
                m = self.merges.get((ids[i], ids[i + 1]))
                if m and (best is None or m[0] < best[0]):
                    best, at = m, i
            if best is None:
                break
            ids[at:at + 2] = [best[1]]
        return ids

    def encode(self, text):
        if not hasattr(self, "byte_id"):
            self.byte_id = {}
            for i, t in enumerate(self.tok_bytes):
                if len(t) == 1 and t[0] not in self.byte_id:
                    self.byte_id[t[0]] = i
            self.special = sorted(((t.decode("latin-1"), i) for i, t in enumerate(self.tok_bytes)
                                   if i in self.added), key=lambda x: -len(x[0]))
        out, i, start = [], 0, 0
        while i <= len(text):
            hit = None
            if i < len(text):
                for t, tid in self.special:
                    if text.startswith(t, i):
                        hit = (t, tid)
                        break
            if hit or i == len(text):
                for w in self._words(text[start:i]):
                    out += self._bpe(list(w.encode("utf-8")))
                if not hit:
                    break
                out.append(hit[1])
                i += len(hit[0])
                start = i
            else:
                i += 1
        return out

    def piece(self, tok):
        """the text of a token, UTF-8 decoded across tokens; '?' for what a
        Tryton str cannot hold (invalid UTF-8, NUL, code points above 9841)"""
        if not 0 <= tok < self.vocab:
            raise IndexError("piece(): token out of range")
        b = self.tok_bytes[tok] if tok < self.ntok else b""
        out = []
        cp, need = self.utf
        for c in b:
            if need and c & 0xC0 == 0x80:
                cp = cp << 6 | c & 0x3F
                need -= 1
                if need == 0:
                    out.append(chr(cp) if 0 < cp <= 9841 else "?")
                continue
            if need:
                out.append("?")
                need = 0
            if c < 0x80:
                out.append(chr(c) if c else "?")
            elif c >= 0xF0:
                cp, need = c & 0x07, 3
            elif c >= 0xE0:
                cp, need = c & 0x0F, 2
            elif c >= 0xC0:
                cp, need = c & 0x1F, 1
            else:
                out.append("?")
        self.utf = [cp, need]
        return "".join(out)
