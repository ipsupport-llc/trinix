# TAR(1)

## NAME

tar - make, list and unpack tape archives

## SYNOPSIS

    tar -c [-hv] [-C DIR] [-j | -z] [-f ARCHIVE] PATH...
    tar -t [-C DIR] [-j | -z] [-f ARCHIVE] [NAME...]
    tar -x [-mpv] [-C DIR] [-j | -z] [-f ARCHIVE] [NAME...]

## DESCRIPTION

**tar** keeps files, directories and their attributes together in one
archive file in the ustar format, the common tar format of Unix
systems.

The first argument may also be written without its `-`, in the old
way, with the letters of other options after it: `tar czf a.tgz dir`
is `tar -c -z -f a.tgz dir`. Options must come before the PATHs and
NAMEs.

- **-c** makes an archive of each PATH, a directory with everything
  in it, and writes it to ARCHIVE or the standard output. The archive
  file itself is not put into it.
- **-t** lists the names of the members of the archive read from
  ARCHIVE or the standard input.
- **-x** unpacks the members into the current directory (or DIR),
  making the directories they need. An existing file of the same name
  is removed first. Each member gets its permissions and modification
  time back, and, when the superuser unpacks, its owner and group.

With NAMEs, -t and -x take only the members with those names, or whose
names start with NAME followed by `/` (the members of a directory).

A member's name is the PATH as given, the leading `/` of an absolute
PATH included: such a member is unpacked to the same absolute place.
Names of 100 characters or more are stored in an extra GNU-style
record, which is also read back, as is the `path` of a POSIX pax
record.

## OPTIONS

- **-f** *ARCHIVE*: the archive file; `-` is the standard input or
  output (the default).
- **-C** *DIR*: change to DIR before making or unpacking the archive.
  With -c the PATHs are then taken from DIR, but ARCHIVE is opened
  first, from the directory **tar** started in.
- **-z**: the archive is compressed by gzip(1): -c passes it through
  `gzip`, -t and -x through `gzip -d`.
- **-j**: the same with bzip2(1).
- **-J**, **-Z**, **-a**: the same with the xz, compress and lzma
  programs, which trinix does not have.
- **-h**: with -c, archive the files symbolic links point to instead
  of the links.
- **-m**: with -x, do not set the modification times; the members get
  the time they are unpacked at.
- **-p**: accepted; permissions are always restored.
- **-v**: with -c and -x, print the name of each member as it is done,
  on the standard output (so with -c only when the archive goes to a
  file: `tar cvf - dir` would mix the names into the archive).

## EXIT STATUS

0 on success, 1 on an error. Most errors (a malformed archive, a file
that cannot be opened or made) stop **tar** at once; a PATH that does
not exist is reported and skipped with -c, and makes the status 1.

## EXAMPLES

    tar cf home.tar -C /home me
    tar czf src.tgz -C /usr/src trinix
    tar tf home.tar
    tar xzf src.tgz
    tar xf home.tar me/notes         # one member
    tar cf - dir | ssh host tar xf -

## STANDARDS

POSIX has no tar (it has pax). This is the traditional tar program,
with ustar archives and the old option form, but none of the
long options, appending (-r, -u), excluding, or listing with details
(-tv lists names only).

Device files and FIFOs in an archive cannot be unpacked on trinix,
which cannot make them (mknod(8)); tar stops there. The archive -c
writes ends after the last member, without the two empty blocks that
usually close a tar file.

On trinix, -z and -j wait for the compressor to finish before tar
exits, so the archive is complete when tar returns, and reading from a
pipe waits until each 512-unit block is whole.

On trivm tar reads and writes chars (trytes), not bytes: a block is
512 trytes and a member's size is counted in trytes. Archives made and
unpacked on trivm keep every file whole, whatever its contents. On
riscv64 or another system, an archive from trivm is a valid tar file
only when its files hold nothing but ASCII text: in the byte view
(tbytes(1)) any other character takes more bytes than the size
recorded for the member.

## SEE ALSO

gzip(1), bzip2(1), tbytes(1), cp(1)
