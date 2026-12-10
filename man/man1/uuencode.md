# UUENCODE(1)

## NAME

uuencode, uudecode - encode a file as text, and decode it again

## SYNOPSIS

    uuencode [-m] [FILE] NAME
    uudecode [-m] [-o OUTPUT] [FILE]

## DESCRIPTION

**uuencode** writes FILE (or the standard input, when FILE is left
out) to the standard output as lines of printable ASCII, which pass
unharmed through mail and other channels made for text. The encoded
text starts with a line `begin MODE NAME`, MODE being FILE's
permissions in octal and NAME the name to give the file when it is
decoded, and ends with a line `end`.

**uudecode** reads such text from FILE (or the standard input) and
writes the decoded file under the NAME of its `begin` line (or
OUTPUT), with the MODE of that line. It finds out by itself whether the
text is in the old uuencode form or in base64 (`begin-base64`). It
writes only to a new or a regular file, or to the standard output
(OUTPUT `-` or `/dev/stdout`); the `begin` line must be the first
line.

## OPTIONS

- **-m** (uuencode): encode in base64, with a first line
  `begin-base64 MODE NAME` and a last line `====`.
- **-m** (uudecode): accepted and ignored; the form is found from the
  first line.
- **-o** *OUTPUT* (uudecode): write to OUTPUT instead of NAME.

## EXIT STATUS

0 on success, 1 on an error (a FILE that cannot be read, a malformed
line or end, an OUTPUT that cannot be written).

## EXAMPLES

    uuencode notes.txt notes.txt > notes.uu
    uudecode notes.uu
    tbytes photo.jpg | uuencode photo.jpg > photo.uu
    uudecode -o - photo.b64 | tbytes -d > photo.jpg

## BUGS

`uuencode - NAME` puts `-` in the `begin` line instead of NAME: leave
FILE out to encode the standard input.

On trivm, a char is a tryte, not a byte, and the code takes it to be
8 bits:

- Only chars below 256 are encoded correctly: ASCII and Latin-1 text
  come through, other characters and binary trytes do not.
- uuencode -m writes its output as whole machine words, which on trivm
  are not four 8-bit characters, so its base64 output is wrong there.
- uudecode of the old form leaves bits above the eighth in the bytes
  it makes, which a binary machine drops; on trivm the decoded data
  is wrong. Base64 (`begin-base64`) input decodes correctly.

So on trivm, decode base64 made elsewhere, and encode with the old
form (no -m) only text below 256, to be decoded elsewhere. To carry
any file, encode its byte view, `tbytes FILE | uuencode NAME`, and
decode it on the other machine; to take in a file encoded elsewhere in
base64, `uudecode -o - FILE.b64 | tbytes -d > FILE`.

## STANDARDS

POSIX uuencode and uudecode, with -m and -o. When uuencode reads the
standard input, the mode in the `begin` line is that of the input (a
pipe's, say), not of any file.

## SEE ALSO

tbytes(1), tbytes(3), ternary(7)
