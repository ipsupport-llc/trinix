# Tryton: the tnn module

Part of the Tryton contract (docs/TRYTON.md), split out by topic: the
bindings to libtnn, ternary neural networks in Tryton.

## Networks (TNN1)

`tnn` binds libtnn (`<tnn.h>`, os/lib/tnn.c): ternary weights packed 27
to a word, integer activations, dense layers computed with TDOT on trit
planes, exactly. tests/ty/digits.ty runs the digits network of nn/:

```python
from tnn import *

m = load("/var/db/nn/digits.tnn")
lines = open("/var/db/nn/digits-test.txt").read().split("\n")
x: list[int] = []
for c in lines[2]:                      # image 0, one char per pixel
    x.append(ord(c) - ord("0"))
logits = forward(m, x)
print(argmax(logits), logits)
```

```
7 [-117, -731, 158, 315, -609, -161, -1134, 949, -237, 93]
```

`import tnn` (then `tnn.load`, `tnn.Model`), `from tnn import *` and
`from tnn import load, forward` all work. Imports come first in the
file (after a docstring); the names are not builtins, so a program
without the import does not compile, as it would not run in Python. An
imported name cannot be reused for a variable, a parameter or a `def`
(valid Python, a compile-time error in v1).

| Tryton | result |
|---|---|
| `load(path) -> Model` | reads a TNN1 model (nn/train_digits.py writes them) |
| `forward(m, x) -> list[int]` | the logits of the last layer for input x (`len(x)` = the first layer's columns) |
| `argmax(xs) -> int` | the index of the first largest element |
| `planes(x, n) -> list[int]` | the n balanced-ternary trit planes of x, `(len(x) + 26) // 27` words each, plane after plane; higher trits are dropped |
| `dense(m, i, p) -> list[int]` | layer i times the vector given as trit planes p (1 to 27 planes of the layer's width) |
| `requant(v, levels) -> list[int]` | a new list: ReLU, then rescaled to 0..levels by the maximum, rounded (v is unchanged) |
| `shape(m, i) -> list[int]` | `[rows, cols]` of layer i |
| `m.name`, `m.levels`, `m.planes`, `m.nlayers` | the model's name, activation levels, planes per activation, number of layers |

`forward(m, x)` is the loop below; written in Tryton it gives the same
logits (tests/ty/digits.ty checks it):

```python
def layers(m: Model, x: list[int]) -> list[int]:
    for i in range(m.nlayers):
        x = dense(m, i, planes(x, m.planes))
        if i < m.nlayers - 1:
            x = requant(x, m.levels)
    return x
```

- A `Model` is an opaque C pointer. It can be stored in variables,
  passed and returned (`m: Model`, `-> tnn.Model`). Printing, `str`,
  comparing or putting it in a list is a compile-time error: Python
  would show its address. Its attributes are read-only.
- Errors stop the program as Python's exceptions do: a missing file
  (FileNotFoundError), a file that is not TNN1, an input of the wrong
  length, planes that do not fit a layer, `argmax([])` (ValueError), a
  layer index out of range, negative ones too (IndexError).
- Results wrap to a 27-trit word, as the machine's arithmetic does.
- **The CPython side.** tests/ty/tnn.py is the module for `python3`. It
  reads the same files and computes the same integers by another
  route: libtnn takes 27 weights per TDOT on packed planes, tnn.py
  unpacks weights and planes into one value per element and sums
  those. pyrun.py makes it importable and maps /var/db/nn to the
  repository's nn/, so digits.ty runs unchanged on both sides.
- Speed: digits.ty classifies 200 images (and runs three of them through
  the loop above again) in 1.1 s of trinix time, the C tool `tnn` in
  0.8 s; `ty -c` takes 0.3 s more. The host's python3 needs 0.3 s.

## Language models (TLM1)

`load(path)` also reads a TLM1 file, a ternary LLaMA-style language
model (`make trilm` converts TriLM 99M into one; nn/README.md). The
model then keeps its state in C: the residual vector x, the KV cache
and the logits of the last `head()`, so the generation loop allocates
nothing per token (a 50304-entry list per token would cost time and
collections). nn/trilm/trilm.ty is the
program:

```python
from tnn import Model, load, encode, piece, embed, attn, mlp, head

m = load("/var/db/nn/trilm99m.tlm")
ids = encode(m, "Once upon a time")
tok = 0
for pos in range(len(ids) + 16):
    embed(m, ids[pos] if pos < len(ids) else tok)
    for l in range(m.nlayers):
        attn(m, l, pos)
        mlp(m, l)
    if pos >= len(ids) - 1:
        tok = head(m)
        print(piece(m, tok), end="")
```

| Tryton | result |
|---|---|
| `encode(m, s) -> list[int]` | the token ids of s (GPT-NeoX byte-level BPE) |
| `piece(m, tok) -> str` | the text of a token; a UTF-8 character split over tokens comes with the token that completes it; what a str cannot hold (invalid UTF-8, NUL, code points above 9841) becomes `?` |
| `embed(m, tok)` | x = the token's embedding (one row read from the file) |
| `attn(m, l, pos)` | x += self-attention of layer l; the token's keys and values go into the cache at pos (0 to `m.ctx - 1`) |
| `mlp(m, l)` | x += the SwiGLU MLP of layer l |
| `head(m) -> int` | the logits of x (kept in the model); the index of the largest |
| `logit(m, i) -> int` | logit i of the last head(), in units of 3^-9 |
| `set_logit(m, i, v)` | changes logit i before `sample()` (repetition penalties are written in Tryton with it) |
| `sample(m, temp, r) -> int` | a token drawn from the last logits at temperature temp/1000 with the random number r >= 0 (temp <= 0: the largest) |
| `cdf(m, tok) -> list[int]` | `[cum, freq, total]` of tok under the last head(): the integer softmax below, for arithmetic coding |
| `findcdf(m, cum) -> list[int]` | `[tok, cum, freq, total]`: the token whose interval holds cum (0 to `totalfreq(m) - 1`) |
| `totalfreq(m) -> int` | the total of the frequencies cdf() gives under the last head() |
| `modelid(m) -> int` | a fingerprint of the loaded model (below), 0 to 3^20 - 1 |
| `slots(m, n, ctx)` | the KV cache becomes n slots (sequences of their own) of ctx positions each, all empty, slot 0 in use; `m.ctx` becomes ctx (1 to the file's context) |
| `use_slot(m, i)` | `attn` reads and writes slot i's keys and values, and `piece` continues slot i's partial UTF-8 character |
| `m.ctx`, `m.dim`, `m.vocab`, `m.eos` | context length (of a slot), width, vocabulary rows, the end-of-text token |

- These names are not in `from tnn import *` (nor in tnn.py's
  `__all__`): programs use `head` and `logits` for their own data.
  Import them by name or use `tnn.head(m)`.
- Slots let one process generate several texts at once, a token of
  each in turn (nn/trilm/serve.ty, like llama.cpp's `--parallel`):
  x and the logits are shared, so a token's embed, layers, head and
  sample run for one slot before another's begin. After `load()` there
  is one slot of the whole context. The slots that fit go into the
  cache `load()` made; the others take memory of their own (16K words
  a position for TriLM 99M).
- **The CDF (for tlz).** `cdf`, `findcdf` and `totalfreq` give the
  cumulative distribution of the last head()'s logits as integers, so
  an arithmetic coder in Tryton (pkg/src/tlz/tlz.ty) spends about
  -log2 p bits per token and its decoder, running the same model,
  finds the token back with findcdf. The frequencies are an integer
  softmax, with the exp tables of `sample` at temperature 1:
  `e[i] = exp(-round((lmax - l[i]) / 3^3))` in units of 3^-12 (the
  logits are in units of 3^-9, the table's argument in 3^-6), S the
  sum of the e[i], and `freq[i] = 1 + e[i] * 3^14 // S`. Every token
  keeps freq >= 1, so any token stays codable, and the total lies
  between vocab and vocab + 3^14 (at most 4833273 for TriLM 99M) --
  the floor of 1 per token is about 1% of the total's mass. The
  functions are in C (os/lib/tlm.c: tlm_cdf, tlm_findcdf,
  tlm_totalfreq) because 50304 logit() calls per token in Tryton
  would dwarf the coder; nn/trilm/tlm.py computes the same integers
  with numpy. A `set_logit` after head() is seen, as with sample().
  `modelid` fingerprints what load() read from the file -- the
  header, the exp tables, the final norm, the head's
  row scales, the layers' scales, the tokenizer's sizes -- mixed
  `h = (h * 257 + v mod 3^20 + 1) mod 3^20` value after value. The
  embeddings (read a row at a time) and the matrices' trits are not
  in it: it names a conversion of a model, which is what a packed
  file must match (tlz stores it and refuses another model). It is
  not a cryptographic hash.
- The TNN1 functions (`forward`, `dense`, `shape`) on a language model,
  and these on a TNN1 model, raise TypeError.
- The CPython side is nn/trilm/tlm.py (numpy), which tnn.py loads when
  `load()` meets a TLM1 file; it computes the same integers.
  tests/ty/pyrun.py finds the model in out/trilm/. The trilm suite
  (tests/trilm/run.sh) runs trilm.ty both ways.
- **On a byte machine (riscv64)** the same TLM1 file loads and gives
  the same tokens and logits: the file there holds each 27-trit word
  as 8 bytes of BCT (the form convert.py writes on the host; a trivm
  file holds the word's 3 trytes -- <tnn.h>'s TLM_WBYTES and
  tlm_rdw), the tokenizer decodes the string's UTF-8 to the code
  points it works on and encodes pieces back, and the arithmetic is
  <tern.h>'s exact emulation. The dense sums there run over weights
  the loader unpacks from the BCT bytes to one signed char each, a
  plain multiply-add giving the same sum as the TDOT planes; that is
  still far slower than TDOT (nn/README.md reports the speeds). The
  suites rv64trilm and rv64tlz check the tokens, logits and CDFs
  against CPython's there, `cdf`/`findcdf`/`totalfreq`/`modelid`
  included, so tlz packs and unpacks across the machines.
