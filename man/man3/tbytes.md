# TBYTES(3)

## NAME

tbytes, tb_encode, tb_decode, tb_read, tb_write, tb_flush - the byte view of a file of trytes

## SYNOPSIS

    #include <tbytes.h>

    struct tbstate { unsigned char b[4]; int n; };

    int tb_encode(long t, unsigned char *b);
    int tb_decode(const unsigned char *b, int n, long *t);
    long tb_read(FILE *f, unsigned char *buf, long n, struct tbstate *s);
    long tb_write(FILE *f, const unsigned char *buf, long n, struct tbstate *s);
    int tb_flush(FILE *f, struct tbstate *s);

## DESCRIPTION

On trivm a file holds trytes, values from -9841 to 9841, and text is one
Unicode code point per tryte. Byte formats (gzip, bzip2, a socket, a
binary machine's files) need bytes. The byte view maps every tryte to
1 to 4 bytes and back, exactly:

- a tryte v of 0 or more is the UTF-8 encoding of the code point v
  (1 to 3 bytes), so a text file reads as the UTF-8 a binary machine
  would have;
- a tryte v below 0 is the 4-byte UTF-8 encoding of 0x10000 - v
  (U+10001 to U+12671), a sequence no tryte otherwise has.

Decoding takes such sequences back to trytes; a byte that starts no
valid sequence becomes a tryte of its own value, so any byte stream
decodes to something.

**tb_encode** writes the bytes of the tryte t to b and returns how many
(1 to 4).

**tb_decode** reads the first sequence from at most n bytes at b and
stores the tryte in *t. It returns the number of bytes consumed, 0 if
it needs more bytes, or -1 if the first byte starts no valid sequence.

**tb_read** reads trytes from f and gives up to n bytes of their byte
view in buf; it returns the number of bytes, 0 at the end of the file.
A tryte whose bytes do not fit is kept in s for the next call; s starts
zeroed.

**tb_write** decodes n bytes from buf into trytes written to f and
returns n. A sequence cut at the end of buf waits in s for the next
call; **tb_flush** ends the stream (a sequence still cut short is
written byte by byte).

On a binary machine (riscv64) a file is bytes already: the view is the
identity and the functions copy.

## EXIT STATUS

tb_read returns the bytes it has, 0 at the end of the file or on a
read error (ferror(f) tells them apart). tb_write returns n, or -1 when
writing to f failed; tb_flush returns 0, or -1 if the stream has an
error.

## EXAMPLES

A tryte file sent through a socket as bytes:

    struct tbstate s = { 0 };
    unsigned char buf[4096];
    long n;
    while ((n = tb_read(f, buf, sizeof buf, &s)) > 0)
        write(sock, buf, n);

## STANDARDS

trinix's own. gzip(1), bzip2(1), the sha\*sum programs, nc -T,
httpd's and wget's `x-tbytes` and the tbytes(1) command use it, so
files of trytes survive channels and machines that carry bytes.

## SEE ALSO

tbytes(1), gzip(1), bzip2(1), nc(1), ternary(7)
