# TERNARY(7)

## NAME

ternary - what a balanced-ternary machine changes for programs

## SYNOPSIS

    trit    -1, 0 or +1
    tryte   9 trits: -9841 .. 9841          char
    word    27 trits: about +-3.8 * 10^12   int, long, pointers

## DESCRIPTION

trivm, the machine trinix was written for, counts in balanced ternary:
each digit, a trit, is -1, 0 or +1, so every number carries its own
sign and rounding is truncation. Memory is addressed in trytes of 9
trits; a word is 27 trits, three trytes. The same trinix also runs on
riscv64, an ordinary binary machine; this page is about trivm.

### What C sees

- **char is a tryte.** Text is one Unicode code point per char (up to
  U+2671), not UTF-8: `strlen` counts characters, and non-Latin text
  works in the shell, the editors and file names. CHAR_BIT is 9.
- **int, long and pointers are words** of 27 trits (INT_MAX and
  LONG_MAX are 3812798742493); long long is 64 bits, computed by the
  library. Unsigned int and long wrap at 2^32, uint16_t and uint8_t at
  2^16 and 2^8 (in a word of storage), unsigned char at 3^9 (0 to
  19682). A program that needs bytes or a signed 32-bit wrap says so
  (`#pragma trc byte_char`, `#pragma trc int32`: trc(1)).
- **EOF is -1, and so is a valid tryte.** getc cannot tell the end of
  a file from a tryte -1 in binary data: use fread and the stream's
  eof and error flags for such data.
- **Sizes are in trytes:** a file's size, st_size, read and write
  counts, a block of the disk (2187 trytes).
- **Floats are ternary too**: a double reaches about 10^4695, so
  1e300 \* 1e10 is no infinity, and there is no -0.0.
- `& | ^` and shifts by a variable are library calls on this machine;
  the ternary operations (tritwise min, max and product, sums and dot
  products of trits) are single instructions: tern(3).

### Bytes and the outside world

Networks, gzip and bzip2 files and the host's files are bytes. A byte
file brought in with the host's `tfs putb` is one byte per tryte. The
byte view, tbytes(3), maps any tryte to 1 to 4 bytes and back (UTF-8
for characters), so text interchanges with binary machines and a file
of trytes survives a channel of bytes: gzip(1), bzip2(1), tbytes(1),
`nc -T`, httpd(8) and wget(1) use it.

### Neural networks

A ternary weight is exactly one trit: a network trained ternary runs
here without a quantization step, with exact integer arithmetic, 27
multiply-adds in one TDOT instruction: tnn(3), tnn(1), trilm(1).

## STANDARDS

trivm can never be formally POSIX: POSIX requires CHAR_BIT 8 and
exact-width 8, 16 and 32-bit types. trinix follows POSIX's interfaces everywhere
else; riscv64 has none of these differences. The machine is described
in /usr/share/doc/reference/ISA.md, the C compiler's data model in
TOOLCHAIN.md there.

## SEE ALSO

tern(3), tbytes(3), tnn(3), trc(1), cc(1), intro(7)
