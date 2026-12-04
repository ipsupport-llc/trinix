# TRILM(1)

## NAME

trilm - generate text with a ternary language model

## SYNOPSIS

    trilm [-m MODEL] [-n N] [-t TEMP] [-s SEED] [-v] [-b] [-d] PROMPT...

## DESCRIPTION

**trilm** loads a language model with ternary weights (TLM1 format,
<tnn.h>; by default TriLM 99M), joins the PROMPT words with spaces,
prints the prompt and then the text the model continues it with, a
token at a time as it is made, up to N tokens or the end-of-text
token.

By default each step takes the most likely token, so the same prompt
always gives the same text. With a temperature (-t) the next token is
drawn at random from the model's distribution, with a Lehmer generator
seeded by SEED: the same SEED gives the same text again.

The arithmetic is in integers, so the tokens and logits are the same
as the reference's on the host, bit for bit. The work of a token is
split by rows among threads, one per hart by default (TRILM\_THREADS),
with the same results as on one.

trilm does in C what the Tryton program /usr/share/nn/trilm.ty does;
it serves as a test and a benchmark.

## OPTIONS

- **-m** *MODEL*: the model file (default
  /var/db/nn/trilm99m.tlm).
- **-n** *N*: generate at most N tokens (default 32). The prompt and N
  together must fit the model's context.
- **-t** *TEMP*: the temperature in thousandths (800 is 0.8); 0, the
  default, takes the most likely token every time.
- **-s** *SEED*: the seed of the random draws (default 1).
- **-v**: print the prompt's token ids, and after each token its
  position, its id and its logit.
- **-b**: benchmark: the instructions spent loading the model, those
  of the first token (its layers and its head) and of the prompt, when
  it runs on one thread, and at the end the tokens per second by the
  clock and the number of threads. The instruction counts are the user
  instructions the kernel reports in /proc/cpuinfo.
- **-d**: debug: after the embedding and each attention and MLP step,
  a checksum and three values of the residual vector, to compare with
  the reference implementation.

## EXIT STATUS

0; 1 when the model cannot be loaded or the prompt is too long for the
context; 2 without a PROMPT.

## ENVIRONMENT

- **TRILM\_THREADS**: the number of threads, the caller among them (by
  default the number of harts).

## FILES

- `/var/db/nn/trilm99m.tlm`: TriLM 99M, converted. It is not on a new
  disk: /usr/share/doc/handbook/08-neural-networks.md says how to get
  it.

## EXAMPLES

    trilm -n 8 A ternary computer is
    trilm -t 800 -s 42 -n 40 Once upon a time
    TRILM_THREADS=1 trilm -b -n 16 Hello

## STANDARDS

Not in POSIX; trinix's own. The model files hold trits packed 27 to a
word and are installed on both machines (in a riscv64 file a word is
8 bytes of BCT; the same tokens and logits, far more slowly).
TriLM 99M is SpectraSuite's model by Nolano.ai, under the Apache 2.0
license.

## SEE ALSO

tnn(1), nproc(1), tnn(3), ternary(7)
