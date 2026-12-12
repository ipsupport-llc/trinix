## TRINIX

The file package installs one text magic file, /pkg/share/misc/magic,
made by concatenating upstream's Header, Localstuff and Magdir
fragments and the trinix fragment.
libmagic reads the text form on every machine; it does not use a
machine-dependent compiled .mgc.

On trivm offsets and sizes in magic entries count bytes of the inspected
file's byte representation (tbytes(3) for a native file, the byte value
itself for a raw one-byte-per-tryte file), not trytes. Numeric magic
types without `le` or `be` are little-endian on trivm, which has no
native byte order. The same text database is used on trivm, riscv64 and
x86_64.

## STANDARDS

From file 5.48, under the BSD-2-Clause-style license in COPYING. The
magic file format is an extension to POSIX.
