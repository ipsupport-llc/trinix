# GZIP(1)

## NAME

gzip, gunzip, zcat - compress and expand files in the gzip format

## SYNOPSIS

    gzip [-cdfhklnNqtvV] [-1 ... -9] [FILE...]
    gunzip [-cfhklnNqtvV] [FILE...]
    zcat [-fhlnNqtvV] [FILE...]

## DESCRIPTION

**gzip** compresses each FILE with deflate into FILE.gz, in the gzip
format of RFC 1952, gives FILE.gz the mode and times of FILE, and
removes FILE. The header keeps FILE's name and modification time.

With -d, or called as **gunzip**, it expands each FILE ending in
`.gz`, `.z` or `.tgz` into the name without the suffix (`.tgz` gives
`.tar`) and removes FILE. The new file gets the mode of FILE and its
modification time; with -N, the name and the time kept in the header
instead. Several gzip streams one after another expand into one file.
**zcat** is gunzip -c: it writes the expanded data to standard output
and keeps the files.

Without FILE, or for a FILE named `-`, gzip works from standard input
to standard output. It does not write compressed data to a terminal,
nor read it from one, unless -f is given.

gzip skips, with a warning: a directory; a FILE that is not a regular
file (a symbolic link, a device) unless -f; when compressing, a FILE
that already has a suffix, unless -f or -c; when expanding, a FILE
without one, unless -c. It does not overwrite an existing file unless
-f is given.

On trivm a file holds trytes and the gzip format is bytes: gzip
compresses the byte view of the file (<tbytes.h>), in which text is
its UTF-8, so a text file's .gz is the one a binary machine makes from
the same text, and any file, programs too, comes back exactly. A .gz
file holds one byte (0 to 255) per tryte. On riscv64 files are bytes
and gzip takes them as they are.

## OPTIONS

- **-c**, **--stdout**, **--to-stdout**: write to standard output and
  keep the files.
- **-d**, **--decompress**, **--uncompress**: expand.
- **-f**, **--force**: overwrite existing files, take files that are
  not regular, a terminal, and files that already have a suffix.
- **-h**, **--help**: print a summary of the options.
- **-k**, **--keep**: keep the input files.
- **-l**, **--list**: for each compressed FILE, print its compressed
  and expanded size, the ratio, and the name it would expand to.
- **-n**, **--no-name**: when compressing, keep no name and time in
  the header; when expanding, do not restore them (the default).
- **-N**, **--name**: when expanding, name the file as the header says
  and give it the header's time.
- **-q**, **--quiet**: no warnings.
- **-t**, **--test**: check that each FILE expands, writing nothing.
- **-v**, **--verbose**: print each file's compression ratio and what
  it was replaced with (with -t: OK for each good file).
- **-V**, **--version**: print the version of gzip and of zlib.
- **-1** ... **-9**, **--fast**, **--best**: faster or smaller; 6 by
  default.

The options come before the files; `--` ends them.

## EXIT STATUS

0 when all went well; 1 after an error (and for a wrong command line);
2 when there was only a warning: a file skipped, or trailing data after
the compressed stream.

## EXAMPLES

    gzip notes.txt                  # notes.txt.gz
    gunzip notes.txt.gz
    zcat log.gz | grep error
    tar -cf - src | gzip -9 > src.tgz
    gzip -l src.tgz

## STANDARDS

Not in POSIX, which has compress instead. This gzip is trinix's own
front end on zlib 1.3.1's deflate and inflate, written to behave like
GNU gzip for the options above; it has no -r (directories) and no -S
(another suffix), and only lowercase `.z` is a suffix. On trivm the
deflate streams are valid but need not equal other zlib builds' byte
for byte. zlib is under the zlib license.

## SEE ALSO

bzip2(1), tar(1), tbytes(1), cksum(1), tbytes(3)
