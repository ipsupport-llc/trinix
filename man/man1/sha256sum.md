# SHA256SUM(1)

## NAME

sha1sum, sha224sum, sha256sum, sha384sum, sha512sum, sha512-224sum, sha512-256sum - print or check SHA checksums

## SYNOPSIS

    sha256sum [FILE...]
    sha256sum -c [LIST...]

The other programs take the same arguments.

## DESCRIPTION

Each program prints the digest of each FILE, or of the standard input
when there is no FILE or a FILE is `-`, by one algorithm of the SHA
family:

| program | algorithm | hex digits |
|---|---|---|
| sha1sum | SHA-1 | 40 |
| sha224sum | SHA-224 | 56 |
| sha256sum | SHA-256 | 64 |
| sha384sum | SHA-384 | 96 |
| sha512sum | SHA-512 | 128 |
| sha512-224sum | SHA-512/224 | 56 |
| sha512-256sum | SHA-512/256 | 64 |

Each line is the digest in lower-case hexadecimal, two spaces and the
file's name (`<stdin>` for the standard input).

With **-c** each LIST (or the standard input) holds lines in that same
form; the program reads each file named there, sums it again and
prints `NAME: OK` or `NAME: FAILED`. A `*` in place of the second
space is also accepted. A line whose digest has the wrong length for
the program counts as badly formed. At the end the program reports on
the standard error how many lines were not in the form, how many files
could not be read and how many sums did not match.

SHA-1 is no longer safe against a deliberate collision; use SHA-256 or
one of the longer sums where that matters.

## OPTIONS

- **-c**: check the sums listed in the files instead of printing new
  ones.
- **-b**, **-t**: accepted and ignored; there is no difference between
  binary and text reading.

## EXIT STATUS

0 when every file was read (and, with -c, every line was well formed
and every sum matched), 1 otherwise.

## EXAMPLES

    sha256sum trinix.img
    sha512sum *.tar > SHA512SUMS
    sha512sum -c SHA512SUMS

## STANDARDS

Not in POSIX; they are the programs other Unix systems have under
these names, without their long options. On trivm the sum is taken
over the byte view of the file (tbytes(3)): each char is encoded as
the bytes it would be on a binary machine, so a text file has the same
sum on trivm as its UTF-8 has elsewhere, and the sums can be compared
across machines. On riscv64 the file is bytes already.

## SEE ALSO

md5sum(1), cksum(1), tbytes(1), tbytes(3)
