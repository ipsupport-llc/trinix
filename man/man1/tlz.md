# TLZ(1)

## NAME

tlz - lossless text compression with TriLM and an arithmetic coder

## SYNOPSIS

    pkg install tlz
    tlz [-c] [-v] FILE
    tlz -d [-c] [-v] FILE.tlz
    tlz -t [-v] FILE.tlz

## DESCRIPTION

**tlz** packs a text file into FILE.tlz and unpacks it again,
losslessly, by the method behind the Hutter Prize winners: the
language model TriLM 99M gives the next token's probabilities, an
arithmetic coder spends about -log2 p bits on the token that comes,
and the decoder runs the same model over the tokens it recovers, so
it sees the same probabilities. TriLM's inference is integer-only
and exact, and the probabilities are an integer
softmax computed in C (`tnn.cdf`), so the encoder and decoder get
the same numbers to the last digit, in trinix and under CPython on a
host alike: a file packed in trinix unpacks on the host and the
other way round, byte for byte.

Packing needs the model, /var/db/nn/trilm99m.tlm (trilm(1) gets it),
and unpacking needs the same one: every token's coding is a forward
pass of the model, so tlz runs at the model's speed, a few tokens
per second in trinix. It is a way to measure the model (the packed
size is its cross-entropy on the text) and to squeeze small texts,
not a gzip(1) replacement.

The text is tokenized with the model's tokenizer and coded in
segments of 128 tokens; each new segment first re-feeds the last 32
tokens of the text so far (they are not coded again), so no position
passes 160 of the model's 256-token context. The first token of the
file has no context and is coded uniformly over the vocabulary. The
overlap costs 32 extra forward passes per 128 coded tokens (a
quarter more model time); restarting cold instead, even with a
224-token block, packed a 3771-character page of the docs 2% larger
(902 bytes against 884).

What is packed is text: the file as read in text mode (one code
point per tryte in trinix on trivm, UTF-8 on a host and in trinix
on riscv64). A text that does not
come back whole from the tokenizer's pieces -- code points above
9841 that a Tryton str cannot hold (CJK, most emoji), NUL, what is
not text at all -- is refused, never packed wrongly. Cyrillic and
the other scripts below code point 9842 pack fine.

### The file format (TLZ1)

Numbers are little-endian:

    offset  size  what
    0       4     "TLZ1"
    4       8     the model's identity (tnn.modelid of the .tlm)
    12      8     the text's length in characters
    20      8     the number of tokens
    28      2     tokens per segment, then 2: the overlap
    32      ...   the coded bytes (bits MSB-first, zero-padded)

The model's identity fingerprints what was read from the .tlm file
(the header, tables and scales; it is not a cryptographic hash), and
tlz refuses to unpack with another model. The coder is a binary
Witten-Neal-Cleary arithmetic coder: the output is bytes, not trits,
so the same file works on the host and on riscv64, where the TLM1
loader reads the model's byte form (8 bytes of BCT a word, the host
file's form) with the same logits and CDFs: tlz is a package for
both machines, a file packed on one unpacks on the other, and the
packed bytes are the same (the header's character count counts code
points, from the text's UTF-8 form, on both).

### Measured

On the tlz test suite's texts, all three packed in
trinix, where the .tlz size includes the 32-byte header (CPython on
a host packs the same .tlz bytes):

| text | chars | tlz | gzip -9 | bzip2 -9 |
|---|---|---|---|---|
| an English paragraph | 320 | 101 | 236 | 259 |
| this system's cat(1) page | 766 | 203 | 480 | 500 |
| a Cyrillic sentence (167 UTF-8 bytes) | 99 | 67 | 154 | 140 |

An empty file packs to the 32-byte header alone.

## OPTIONS

- **-d**: unpack FILE.tlz (to FILE, the suffix dropped).
- **-t**: test FILE.tlz: unpack it in memory, check the length, and
  write nothing.
- **-c**: write to the standard output instead of a file, and keep
  the input.
- **-v**: report to standard error: characters, tokens, packed size,
  the ratio, bits and trits per character (the same count in trits,
  bits x log3 2), and the time and tokens per second where a clock
  is readable (/proc/uptime).

Without -c and -t the input is removed after a successful pack or
unpack, as with gzip(1); an output file that exists is refused.

## EXIT STATUS

0; 1 when a file cannot be read, packed or unpacked (not text, no
model, another model's file, corrupt); 2 for a wrong command line.

## ENVIRONMENT

- **TLZ_MODEL**: the model file (default /var/db/nn/trilm99m.tlm).

## FILES

- /var/db/nn/trilm99m.tlm: the model; the same one must unpack what
  it packed.

## EXAMPLES

    pkg install tlz
    tlz -v letter.txt          # -> letter.txt.tlz, letter.txt removed
    tlz -t letter.txt.tlz      # check it
    tlz -d letter.txt.tlz      # -> letter.txt again
    tlz -c notes.txt > notes.tlz

## STANDARDS

Not in POSIX; trinix's own.

## SEE ALSO

trilm(1), tnn(1), gzip(1), bzip2(1), ty(1), pkg(8)
