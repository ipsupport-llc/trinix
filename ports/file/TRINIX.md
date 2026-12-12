# file 5.48 on trinix

file 5.48 from https://astron.com/pub/file/file-5.48.tar.gz, SHA-256
`ed14656883b23a364b4057c05595d93252da9bc473d30106519519d0da141283`.
The license is upstream's BSD-2-Clause-style COPYING; some vendored
files carry their own BSD notices, collected in licenses/file.txt.
`pkg install file` provides file(1), the magic(5) manual and the text
magic database.

Makefile.trinix builds the libmagic sources into libport.a and links
src/file.c with it. It concatenates magic/Header, magic/Localstuff and
the sorted magic/Magdir fragments into one text database, which the
package installs as /pkg/share/misc/magic (config.h's MAGIC path). The
base does not carry it: 1.9 MB of no use without the program (it filled
the boot suite's disk). The ports suite puts the built database beside
the program (file_DATA) and the check names it with $MAGIC. libmagic parses the text form on every machine. No compiled
magic.mgc is installed: its layout is the host's struct magic layout,
so one made on a build host would be wrong on trivm.

## Changes to upstream

- config.h is the port's hand-written configure result. On trivm it
  uses trc's byte_char mode (unsigned char stores values 0..255) and
  int32 mode (exact-width 32-bit arithmetic wraps in binary). It turns
  compression helpers, seccomp, Landlock, xlocale and threads off.
  BUILTIN_ELF and ELFCORE are on only for the binary machines.
- src/magic.h is generated from the unmodified src/magic.h.in by the
  substitution configure would make, with MAGIC_VERSION 548.
- src/magic.c and src/funcs.c read the inspected input as bytes on
  trivm. A raw file (one byte value 0..255 in each tryte, as tfs putb
  or a `.bytes` test fixture stores it) remains those bytes. Any other
  file goes through the byte view of tbytes(3), so text reads as the
  UTF-8 it would have on a binary machine. This is necessarily a
  convention: native text using only code points 0..255 looks the same
  as raw bytes. Regular-file allocation uses at most four times the
  file's tryte count rather than always allocating seven megabytes.
- src/buffer.c and src/funcs.c make negative offsets and other tail
  reads count bytes of that representation on trivm. st_size counts
  trytes, so the tail reader scans a regular file once to learn the
  byte length and once to copy the tail, restoring the descriptor's
  position.
- src/softmagic.c uses fixed magic-format widths (2, 4, 8 and 16 bytes)
  rather than sizeof the trivm objects. Explicit le/be types are decoded
  byte by byte. Types without an endian suffix are little-endian on
  trivm, which has no native byte order. IEEE float and double magic
  values are decoded from their binary32/binary64 bit patterns because
  trivm floating point is radix-3, not IEEE. GUID comparison uses 16
  bytes.
- src/funcs.c parses and prints GUIDs as their defined byte sequences on
  trivm instead of overlaying struct guid on memory.
- src/is_simh.c reads tape record lengths as four little-endian bytes
  and uses four-byte record widths on trivm.
- src/apprentice.c does not apply the compiled-database FILE_MAGICSIZE
  check on trivm; trinix reads the text database. It does not force
  MAGIC_CHECK on trinix, since upstream's text database has known
  duplicate fragments and is parsed every time (`file -c` still checks
  it). Equal-strength entries keep input order, with a cheap total
  order for qsort, instead of paying for upstream's whole-struct memcmp
  tie break on every comparison; the strength order is the semantic
  one. Numeric parsing casts through exact-width int16_t/int32_t types.
- doc/file.man and doc/magic.man have their @VERSION@, @SYSEXPDIR@ and
  date substitutions filled. magic.man also has the small SYNOPSIS
  section the trinix manual shape requires.
- magic/Magdir/trinix is new. It identifies a TRX by the byte view of
  its first word: 3^14 has trytes 0, 243, 0, hence 00 C3 B3 00. It
  identifies host-format trivm TFS images by the first BCT bytes of
  superblock word 1594325 at the two superblock offsets used by the
  current and first layouts, and binary TFS images by the little-endian
  `TFS9` word at block 257. .tpk and .tbase have no reliable
  uncompressed signature because they are gzip'd tar archives; the file
  says so in comments.

## Base-system changes

libc gained memmem(3), with its manual page and tests, because
apprentice.c uses it. math.h gained the standard comparison macros
isunordered, isgreater, isgreaterequal, isless, islessequal and
islessgreater for softmagic.c. Both are small generic additions; they
are not in this directory.

## What does not work or is left out

Compression inspection (`-z` and `-Z`) is not built: the compressed file
itself is still recognized, but file does not decompress it for a second
pass. seccomp, Landlock, xlocale and threads are absent. On trivm the
built-in ELF note/core interpreter and the CDF/OLE compound-file walker
are off because their packed binary structs assume binary machine
layout; the magic database still recognizes ordinary ELF files and OLE
files. Floating-point magic comparisons are approximate where a binary
IEEE value has no exact radix-3 representation.

## Check

The check uses file as a user would on ASCII and Cyrillic UTF-8 text, an
empty file, a directory, a shell script, a symlink with and without -L,
a PNG and PDF fixture, a ZIP archive (whose magic uses a negative end
offset) and an ASF GUID fixture, the machine's own /bin/ls,
gzip/bzip2/xz/zstd streams, MIME type and encoding output, -b, -f and a
missing file. This tree's gzip, bzip2, xz and zstd ports made the
compressed fixtures in a riscv64 trinix guest; the harness's `.bytes`
rule installs them one byte per tryte on trivm. trivm and riscv64 have
separate expected outputs because /bin/ls is a TRX on one and an ELF on
the other.
