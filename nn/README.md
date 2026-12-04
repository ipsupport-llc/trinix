# nn: ternary networks for trinix

- `train_digits.py`: trains a 784-256-10 MLP with ternary weights
  {-1, 0, +1} and integer activations on the host (numpy), on digits it
  draws itself (see Data). It writes `digits.tnn` (the model, TNN1 text)
  and `digits-test.txt` (200 test images with the host's predictions
  and logits).
- In trinix: `tnn /var/db/nn/digits.tnn /var/db/nn/digits-test.txt`
  runs the model with libtnn (`<tnn.h>`, os/lib/tnn.c). Add `-show N`
  to draw image N.
- In Tryton: `ty tests/ty/digits.ty` does the same through the `tnn`
  module (docs/TRYTON-TNN.md).

## How it runs

A dense layer is computed with TDOT, 27 ternary multiply-adds per
instruction. Weights are packed 27 to a word. The input vector is
split into balanced-ternary trit planes (values 0..40 take 4 planes),
and the dot product of a row with plane j is weighted by 3^j. Between
layers, ReLU and an integer rescale to 0..40 keep everything integer,
so trinix reproduces the host's logits exactly (tests/nn/run.sh).

Results:

| measure | value |
|---|---|
| host, 5000 generated test images | 97.7% |
| trinix, the 200 exported | 97.5%, every logit equal to the host's |
| speed in trinix | about 3 ms per image |

To retrain:

```
python3 -m venv /tmp/venv
/tmp/venv/bin/pip install numpy
/tmp/venv/bin/python nn/train_digits.py nn/digits.tnn nn/digits-test.txt 200
```

It takes about 10 s and needs nothing else: the data is generated.

## TriLM 99M: a ternary language model (nn/trilm)

TriLM 99M (SpectraSuite by Nolano.ai, Apache 2.0) is a LLaMA-style
model trained with ternary weights. `make trilm` downloads the
checkpoint (a pinned revision, 200 MB) into out/trilm/hf, converts it
with nn/trilm/convert.py (numpy, in a venv of its own) into
out/trilm/trilm99m.tlm, and the next install puts it into
/var/db/nn/ with its LICENSE and NOTICE, when the image has room
(about 20500 blocks; `tfs grow`). Without it, trilm.ty run on a
terminal offers to download the converted model (139 MB, the byte view
of its trytes, made by nn/trilm/tbview.py) from Hugging Face,
roman220220/trilm-99m-trinix, when the disk has room: `wget --tbytes`
turns it back into trytes, and its LICENSE and NOTICE are copied
beside it from /usr/share/licenses (trilm, trilm.NOTICE), where every
trivm disk has them (licenses/components). Then, inside trinix:

```
$ ty /usr/share/nn/trilm.ty                      # no prompt: "Once upon a time", drawn
$ echo 'A ternary computer is' | ty /usr/share/nn/trilm.ty
$ printf '#temp=0\n#n=40\nOnce upon a time\n' | ty /usr/share/nn/trilm.ty
Once upon a time, the first of these days is when I'm not sure what to do. ...
$ trilm -b -n 8 A ternary computer is      # the same in C, with instruction counts
```

trilm.ty (Tryton) reads the prompt from stdin (lines `#n=40`,
`#temp=800`, `#seed=7`, `#rep=1300`, `#window=64`, `#trace=1` set options; with stdin a terminal or
no prompt in it, the prompt is "Once upon a time"), tokenizes, runs the layers through
the tnn module and prints the text token by token, by default until
the context (256 positions) is full or the model ends the text. By
default (`#temp=800`) it draws tokens, and the seed (`#seed=0`, the
default) is random and printed at the end, `(seed N)`: `#seed=N` gives
that text again. With `#temp=0` it takes the most likely token, so a
prompt always gives the same text (the suites trilm and openai use
that). A repetition penalty is on by default (`#rep=1300`,
as llama.cpp's repeat_penalty 1.3 over the last `#window=64` tokens; `#rep=1000`
turns it off): without it the greedy 99M model soon loops ("I was hooked. I
was hooked. ..."). It is written in Tryton with `logit` and `set_logit`, in
integers, so CPython still gives the same tokens. Under CPython
(tests/ty/pyrun.py) it prints the same, logits included.

### The model

| part | shape | in the checkpoint | in trinix |
|---|---|---|---|
| 16 layers: q, k, v, o | 512 x 512 | fp16, exactly {-1, 0, +1} x one scale per matrix (0.085..0.76) | the trits packed 27 to a word, the scale as a 13-trit mantissa x 3^e |
| gate, up / down | 1280 x 512 / 512 x 1280 | the same | the same |
| RMSNorm weights | 33 x 512 | fp16 | integers, a power-of-3 unit per vector |
| embeddings | 50304 x 512 | fp16 | 9-trit integers (one tryte), a scale per row; read from the file, one row per token |
| LM head (not tied) | 50304 x 512 | fp16 | 4-trit integers (-40..40), a scale per row, as 4 trit planes |
| tokenizer | GPT-NeoX BPE, 50277 tokens, 50009 merges | | bytes, merge triples, character classes |

48.2M of the 99.7M parameters are ternary. Every linear-layer matrix
has exactly two magnitudes, 0 and its scale; convert.py checks that.

The file (TLM1, first word 3^14 + 5) is 14.76M words (44.3M trytes,
118 MB on the host): body 1.81M words, head 3.92M, embeddings 8.70M,
tokenizer 0.31M. A process holds about 10.3M words (31M of its 43M
trytes): the ternary layers 1.81M, the head 3.82M, the KV cache for 256
positions 4.19M, tokenizer and tables 0.5M. RAM and the address space
stay as they were.

The one host file serves both machines: its words are 8 bytes of BCT
each, which `tfs put` turns into 3 trytes a word for a trivm disk and
stores as they are for a riscv64 one; the loader reads either form
(<tnn.h>: tlm_rdw, TLM_WBYTES), and install.sh puts the model into a
riscv64 image with room, as into a trivm one (TRINIX_NO_TRILM=1
leaves it out on both). On riscv64 the loader unpacks the matrices
and the head from the BCT bytes to one signed char a weight and the
dense sums are plain multiply-adds -- the same exact integers as the
TDOT planes and as tlm.py, at a binary machine's pace (the packed
kernels through <tern.h> remain the definition). The suites
rv64trilm and rv64tlz check the tokens, logits and CDFs against
CPython's there. The download trilm.ty offers inside trinix is the
tryte form, for trivm; a riscv64 disk gets the model from
`make trilm` on the host through install.sh.

### Integer inference

Everything is integer, and every rounding is defined, so os/lib/tlm.c
(trinix) and nn/trilm/tlm.py (host, numpy) give the same logits. Fixed
point uses powers of 3: rounding a value to k fewer trits is one shift
in balanced ternary (`__tshl`), and it rounds to nearest with no ties.
A scale is m x 3^e with m in [3^12, 3^13).

- **Matrix x vector.** The input vector is quantized per token to
  -121..121 (absmax, like BitNet's 8 bits; 5 trits), split into 5 trit
  planes, and each 27-weight word of a row meets each plane in one TDOT:
  acc = sum_j 3^j sum_c TDOT(W[c], plane_j[c]), exact. The result is
  scaled by (matrix scale x input step) into a fixed unit.
- **RMSNorm.** x is shifted so its largest element is near 3^9..3^10,
  the sum of squares and an integer square root give the rms (eps is
  below the resolution and dropped); norm weight times x goes straight
  into the absmax quantization, so the 1/rms only enters the step.
- **RoPE**: cos and sin for 256 positions in units of 3^-12, a table in
  the file. q, k, v in units of 3^-7, the residual in 3^-10.
- **Softmax**: scores q.k/8 in units of 3^-6; exp(-u) from two tables
  (exp(-k) for k < 16 and exp(-j/729)), 3^-12; probabilities normalized
  to 3^12; the output sum_t p_t v_t shifted back by 12 trits.
- **SiLU**: sigmoid(g) = 1/(1 + exp(-|g|)) from the same exp tables,
  then g x sigmoid x up, quantized per token for the down projection.
- **Head**: 4 weight planes x 5 activation planes = 20 TDOTs per word;
  logits in units of 3^-9.
- **Sampling** (`sample`): weights exp(-(lmax - l)/T) from the exp
  table, a token by a random number modulo their sum.
- **Tokenizer**: GPT-2's pre-tokenizer regex written out by hand, with
  letter/number/space classes for code points up to 9841 taken from
  Python's unicodedata; added tokens (runs of spaces, <|endoftext|>)
  first, then BPE by merge rank. No NFC normalization.

### What it costs

nn/trilm/quality.py compares the integer model with the original in fp32
(transformers + torch, not part of `make trilm`), on 256 tokens of
English text:

| | perplexity | top-1 agreement with fp32 | mean KL(fp32, int) |
|---|---|---|---|
| fp32 (the checkpoint) | 49.76 | | |
| integer, 5 activation planes (default) | 50.15 | 91.4% | 0.016 |
| integer, 6 activation planes (`TRILM_APLANES=6`) | 49.69 | 95.3% | 0.0035 |

(The 6-plane file runs the generic C paths in trinix; its logits equal
the reference's too.) The activation quantization is nearly all of it: with only the head at
4 trits the float model's perplexity is 49.72; the embeddings at 9 trits
change nothing. 6 planes cost 20% more TDOTs. The tokenizer encodes the
test strings (spaces, tabs, digits, accents, CJK, contractions,
<|endoftext|>) as Hugging Face's does. Greedy continuations agree with
fp32 for a while and then drift (the first 6 to 24 tokens of 24 on five
prompts), as any small change does to a greedy 99M model.

### Speed (one hart)

| per token | instructions |
|---|---|
| 16 layers, a short context | 40M (29M in the TDOT kernel) |
| attention, per position already in the cache | +0.2M (81M for the layers at position 204) |
| head | 57M |
| loading the model | 31M, once |

About 0.45 s per generated token on an M5 host with a short context,
0.65 s at position 200; a prompt token skips the head. The context is
256 positions (`TRILM_CTX` at conversion; the KV cache takes 16K words
per position). The kernels are hand-written
(os/lib/arch/trivm/tlm_s.tas): two rows share the plane loads, 15.5 instructions per weight word, and the head
kernel keeps 8 sums, one per weight-plane + activation-plane, 13.25
instructions per word of 4 planes. trc's code for the same loops took
21 and the first version spent 231M per token.

### Threads

The matrix products run on all harts (os/lib/tlmpar.c): tlm_load makes
a pool of worker threads (`<pthread.h>`), as many as there are harts, or
`TRILM_THREADS`. Each product (q, k, v, o, gate, up, down, the head) is
split by rows; the caller does the first part, the workers the others,
and a counter by CAS tells the caller when all are done (a worker spins
a little, then sleeps on a futex). The head's scaling of its 50304
logits is split the same way (each part finds its first largest logit;
merged in row order, that is the same argmax), and from position 32 on
so is attention, by heads (each part has its own row of scores). Every
row goes through the same code as on one thread, so the logits are the
same bit for bit; the trilm suite checks that on 4 harts at 1 and 4
threads, also over 44 positions. trilm.ty needs no change. `trilm -b`
prints the tokens per second by the clock.

Measured with `trilm -b -n 24 The capital of France is` on an M5 host
(4 performance and 6 efficiency cores, other work running: load 4-6),
the best of two runs:

| harts (trivm -c) | threads | tokens/s | speedup |
|---|---|---|---|
| 1 | 1 | 2.42 | 1 |
| 2 | 2 | 3.89 | 1.6 |
| 4 | 4 | 4.36 | 1.8 |
| 4 | 1, 2, 4 (one boot) | 2.20, 3.72, 3.83 | |

What limits it, from `trivm -P` and `-K` profiles:
- Amdahl: on one thread 85% of the user instructions are in the split
  parts (head kernel 48%, layer kernel 33%, head scaling 4%); the other
  15% (scalev, quantization, trit planes, SiLU, attention below position
  32, the Tryton or C loop) runs on one hart. That bounds the speedup at
  1.74 on 2 harts (measured 1.6) and 2.76 on 4.
- The big lock: at 4 threads 16% of the steps are in the kernel (the
  model load included), half of them waiting for the lock: futex sleeps
  and wakes when a worker's spin ran out. A 15x longer spin halved that
  but did not change tokens/s.
- The host: harts are host threads. With 4 harts on a loaded host some
  run on efficiency cores, and since every product is split in equal
  parts, each waits for the slowest hart. On 1 hart, 4 threads cost 25%
  (the spinning workers take time slices).

Next: parts taken from a shared counter instead of fixed ones, and the
per-product serial steps split too.

### On riscv64

The same model, programs and integer results on the binary machine
(docs/ARCH-PORT.md "Model files"), the control group: no TDOT, the
sums over weights unpacked to a signed char each at load. Measured
by suite rv64trilm (`trilm -b -n 2`, the same emulator and host as
the trilm suite's numbers beside them):

| machine | harts/threads | tokens/s |
|---|---|---|
| trivm | 1 | 2.47 |
| trivm | 4 | 6.25 |
| riscv64 | 1 | 0.16 |
| riscv64 | 4 | 0.28 |

About 15-22 times slower per token, and loading takes tens of
seconds (the unpack). tlz runs there at that pace, a token at a
time; suite rv64tlz.

### An OpenAI-compatible API (serve.ty)

nn/trilm/serve.ty is an HTTP server in Tryton that answers like
OpenAI's API, so the model can be used from the host with curl or the
`openai` client. In trinix (an image with the model, from
`./trinix.sh --disk 59049 -N 8080:8080`):

```
# ty -c /usr/share/nn/serve.ty -o /tmp/serve      # once; ty serve.ty also works
# /tmp/serve 8080 &
trilm-99m: OpenAI API on port 8080, 3 slots of 128 positions (/health, /v1/models, /v1/completions, /v1/chat/completions)
```

From the host:

```
curl http://127.0.0.1:8080/v1/models
curl http://127.0.0.1:8080/v1/completions -d '{"model":"trilm-99m","prompt":"Once upon a time","max_tokens":20}'
curl -N http://127.0.0.1:8080/v1/chat/completions -d '{"messages":[{"role":"user","content":"Hi"}],"stream":true}'
```

```python
from openai import OpenAI
c = OpenAI(base_url="http://127.0.0.1:8080/v1", api_key="none")
r = c.chat.completions.create(model="trilm-99m", messages=[{"role": "user", "content": "Hi"}], max_tokens=20)
for ch in c.completions.create(model="trilm-99m", prompt="Once upon a time", max_tokens=20, stream=True):
    print(ch.choices[0].text, end="", flush=True)
```

- Endpoints: GET /health (`{"status":"ok"}`, as llama.cpp's), GET
  /v1/models (and /v1/models/trilm-99m), POST
  /v1/completions, POST /v1/chat/completions; `"stream": true` sends
  server-sent events in OpenAI's chunk format, ending with
  `data: [DONE]` (`stream_options.include_usage` adds the usage chunk).
  Errors come in OpenAI's shape (`{"error": {"message", "type",
  "param", "code"}}`) with 400, 404, 405, 411 or 413.
- Fields: `prompt` (a string, a list of one string, or token ids),
  `messages` (content a string or text parts), `max_tokens` /
  `max_completion_tokens` (default: the rest of the slot's
  context), `temperature` (default 1, as OpenAI's; 0 is greedy), `seed`
  (default: random), `stop` (a string or a list), `n` (only 1). The
  answer has `usage` and `finish_reason` (`stop` at a stop string or
  the end of text, `length` otherwise).
- Penalties, on the last `repeat_last_n` tokens (default 64, prompt
  included, as llama.cpp's server): `repetition_penalty` (or
  `repeat_penalty`) is trilm.ty's, 1.3 by default (1 turns it off), so
  a greedy completion is the text trilm.ty writes; `frequency_penalty`
  and `presence_penalty` (default 0, -2 to 2) are OpenAI's, subtracted
  from the logit (count x frequency + presence, a logit unit being
  3^9 of tnn's).
- TriLM is a base model, not a chat model: the messages become a
  transcript, `System: ...`, `User: ...`, `Assistant: ...`, one per
  line, then `Assistant:`; the answer stops at the next `\nUser:`.
- Tryton v1 has no dicts and no floats: the program scans the JSON
  itself (numbers such as `0.7` become thousandths). Characters a
  Tryton str cannot hold (above U+2649, e.g. CJK and emoji) reach the
  model as `?`.
- Many clients at once, as llama.cpp's server does it: one process,
  one `select()` loop over non-blocking sockets, no threads. Up to 64
  connections are open at a time (`--max-conns N`); fewer when the soft
  limit on open files (/proc/self/limits; 256 by default in trinix,
  docs/OS.md "Limits") leaves no room for them besides stdin, stdout,
  stderr, the model, the listener and one for /proc. More wait in the
  listen backlog (128), and when one is waiting an idle
  kept-alive connection is closed for it. HTTP/1.1 keep-alive (and
  pipelining) by default, `Connection: close` or HTTP/1.0 to close; a
  stream on a kept connection is sent chunked. A kept connection with no
  request for 30 s is closed, a request that does not arrive in 60 s
  and a reader that takes nothing for 60 s are dropped (the clock is
  /proc/uptime; under CPython without /proc nothing times out).
- Generations run in slots (`-np N`, default 3), each with its own KV
  cache of `-c` / N positions (`-c 384`: 128 each; at most the model's
  256), like llama.cpp's `--parallel` and `--ctx-size`. The slots take
  turns a token at a time (a prompt token or a generated one), so
  their streams move together; requests that need no model (models,
  health, errors) are answered between two tokens, and a request that
  finds every slot busy waits for one, first come first served. A
  stream whose client reads slowly stops its slot once 16 KB are
  unsent; a client that leaves mid-stream frees its slot at once.
- Each slot keeps the keys and values of its last request: a new
  request goes to the free slot that holds the longest start of its
  tokens (a chat that goes on finds its earlier turns there) and
  computes only the rest; then to the least recently used. `--no-reuse`
  turns that off. A line per request goes to stdout, with its slot and
  how many tokens came from the cache.
- Speed, in the suite (one hart, an M5 host): one stream alone writes
  1.6 to 2 tokens/s; three at once 1.4 to 1.7 tokens/s in all, a third
  of that each, since the turns share the hart (no batching: each token
  still reads all the weights). /v1/models or /health during a
  generation is answered in about 0.6 s, one token's time.
- Memory: a position of KV cache is 16K words, so 3 slots of 128 take
  6.29M words, 2.1M more than the one 256-position cache `load()` makes
  (`slots()` puts the slots that fit there and allocates the rest). The
  process holds about 17440 pages (of 19683) after loading; with `-c 256`
  (`-np 2`: two slots of 128) about 14560, as with one slot. Tryton
  collects garbage (docs/TRYTON-MEMORY.md), so the server then stays
  in flat memory: the suite sends 450 cheap requests (the model list,
  one-token completions, bad JSON, unknown URLs) and checks the pages
  over the last 300 of them (before the collector, about 10 pages per
  request, and a server stopped after some hundreds of requests).
- The same file runs on the host under CPython with the reference
  (`out/trilm/venv/bin/python -u tests/ty/pyrun.py nn/trilm/serve.ty
  8080`) and gives the same answers. The suite `openai`
  (tests/openai/run.sh, tests/openai/openai.py) compares every answer of the
  server in trinix, reached through `trivm -N`, with that one (run with
  `--no-reuse`, so the cache is checked too), and checks streaming,
  stop strings, a seed, a client that leaves mid-stream and the errors.
  tests/openai/openai_conc.py then runs three streams with different
  parameters at once (tokens interleaved, each text the same as served
  alone), times /v1/models and /health during a generation, sends five
  requests on one kept-alive connection (two pipelined, a chunked
  stream among them), drops a client mid-stream beside another stream,
  and holds ten connections open at once.
  It uses only Python's standard library; the `openai` client
  was tried by hand against the same server.

### Files

- convert.py: download and conversion; quality.py: the comparison
  above; tlm.py: the format and the integer reference; trilm.ty: the
  program; serve.ty: the OpenAI-compatible server; LICENSE, NOTICE:
  TriLM's license and what the conversion changed.
- os/lib/tlm.c, tlm_s.tas, tlmpar.c (threads), tlmtok.c (load,
  KV-cache slots, tokenizer), tylm.c (the Tryton bindings);
  os/bin/trilm.c (the C driver).
- tests/trilm/run.sh: the suite `trilm`, tests/openai/run.sh (with
  openai.py and openai_conc.py) the suite `openai`; both are skipped
  without the model. tests/rv64/trilm/run.sh is suite `rv64trilm`
  (the same tokens and logits on riscv64, and its tokens per second),
  tests/rv64/tlz/run.sh suite `rv64tlz` (tlz across the machines).

Next: bigger TriLMs (190M..3.9B: more memory, the same code), then
BitNet b1.58 2B4T (ternary weights,
8-bit activations, about 2B weights: more RAM and address space).

## Data

The digits are made by train_digits.py: a 5x7 pixel font with two
styles per digit, drawn into 28x28 with a random rotation (up to 14
degrees), shear, scale, offset and stroke width, blurred and noised,
all from fixed seeds (30000 for training, 5000 more for testing). No
outside data set is used, so the files carry the repository's license.
(An earlier version trained on MNIST, whose license is unclear.)
