# MD5SUM(1)

## NAME

md5sum - print or check MD5 checksums

## SYNOPSIS

    md5sum [FILE...]
    md5sum -c [LIST...]

## DESCRIPTION

**md5sum** prints the MD5 digest of each FILE, or of the standard
input when there is no FILE or a FILE is `-`. Each line is the digest
in 32 lower-case hexadecimal digits, two spaces and the file's name
(`<stdin>` for the standard input).

With **-c** each LIST (or the standard input) holds lines in that same
form; **md5sum** reads each file named there, sums it again and prints
`NAME: OK` or `NAME: FAILED`. A `*` in place of the second space, as
other systems write for binary mode, is also accepted. At the end it
reports on the standard error how many lines were not in the form, how
many files could not be read and how many sums did not match.

MD5 is broken as a guard against tampering; it still serves to notice
damage in copying. sha256sum(1) is the better check.

## OPTIONS

- **-c**: check the sums listed in the files instead of printing new
  ones.
- **-b**, **-t**: accepted and ignored; there is no difference between
  binary and text reading.

## EXIT STATUS

0 when every file was read (and, with -c, every line was well formed
and every sum matched), 1 otherwise.

## EXAMPLES

    md5sum /etc/passwd
    md5sum *.c > SUMS
    md5sum -c SUMS

## STANDARDS

Not in POSIX; it is the program other Unix systems have under this
name, without their long options. On trivm the sum is taken over the
byte view of the file (tbytes(3)): each char is encoded as the bytes it
would be on a binary machine, so a text file has the same sum on trivm
as its UTF-8 has elsewhere, and the sums can be compared across
machines. On riscv64 the file is bytes already.

## SEE ALSO

sha256sum(1), cksum(1), tbytes(1), tbytes(3)
