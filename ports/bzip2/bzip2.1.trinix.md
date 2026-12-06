## STANDARDS

bzip2 is not in POSIX. On trinix, bzip2, bunzip2 and bzcat are one
program. It compresses the byte view of a file (tbytes(3)): text is
its UTF-8 bytes and a tryte that is no character takes four bytes, so
a .bz2 made here is read by bzip2 on any other system and the other
way round, and any trinix file, a program too, comes back exactly.
The output is upstream's, byte for byte. Compressing with -9 takes
about 9 million trytes of memory.

This page is bzip2 1.0.8's own bzip2.1 by Julian Seward, converted to
Markdown by man/troff2md.py; it is under bzip2's BSD-style license
(ports/bzip2/LICENSE).
