# CKSUM(1)

## NAME

cksum - a CRC checksum and the size of files

## SYNOPSIS

    cksum [FILE...]

## DESCRIPTION

**cksum** prints, for each FILE, a 32-bit cyclic redundancy check of
its contents, its length and its name: `CRC LENGTH NAME`. Without FILE,
or for `-`, it reads the standard input and prints no name.

The CRC is the one POSIX defines (the polynomial of Ethernet, over the
data followed by its length), so two copies of a file give the same
number.

## EXIT STATUS

0, or 1 when a file could not be read.

## EXAMPLES

    cksum disk.img
    cksum *.tar.gz > SUMS

## STANDARDS

POSIX cksum.

On trivm cksum reads the file's trytes, one per character, not the
UTF-8 bytes that other systems sum, and the length is in trytes. Its
CRC agrees with theirs only for a file of ASCII characters. md5sum(1)
and the sha sums read a text file's UTF-8 bytes and agree with other
systems for any file.

## SEE ALSO

md5sum(1), sha256sum(1), cmp(1)
