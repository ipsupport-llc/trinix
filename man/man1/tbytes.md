# TBYTES(1)

## NAME

tbytes - convert a file of trytes to bytes and back

## SYNOPSIS

    tbytes [-d] [FILE]

## DESCRIPTION

On trivm a file holds trytes, and a tryte is any value from -9841 to
9841, while a socket, a pipe to a binary machine or a byte format
carries values from 0 to 255. **tbytes** writes FILE, or standard
input, in the byte view of <tbytes.h>, in which every tryte survives;
with **-d** it decodes such bytes back into the trytes.

The byte view:

- a tryte v of 0 or more is the UTF-8 of the code point v (one to
  three bytes), so a text file comes out as the UTF-8 a binary machine
  would have for the same text;
- a negative tryte v is the four-byte UTF-8 of 0x10000 - v (U+10001 to
  U+12671), sequences no tryte of text uses;
- decoding takes those sequences back; a byte that starts no valid
  sequence becomes a tryte of its own value, so any bytes decode to
  something, and a sequence cut short by the end is written byte by
  byte.

gzip(1), nc(1) -T, httpd(8) and wget(1) use the same view. On riscv64
a file is bytes already, and tbytes copies it unchanged both ways.

## OPTIONS

- **-d**: decode bytes into trytes. It must be the first argument.

## EXIT STATUS

0, or 1 when FILE cannot be opened or the output cannot be written.

## EXAMPLES

    tbytes < /bin/sh | nc otherhost 7777     # send a program
    nc -l 7777 | tbytes -d > sh              # receive it
    tbytes /bin/ls > ls.bytes
    ssh host 'tbytes /bin/x' | tbytes -d > x

## STANDARDS

Not in POSIX; trinix's own, for a machine whose characters are not
bytes. Text in the view is plain UTF-8, so a byte machine reads a
converted text file as it is.

## SEE ALSO

nc(1), gzip(1), wget(1), httpd(8), tbytes(3), ternary(7)
