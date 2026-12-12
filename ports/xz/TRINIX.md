# XZ Utils 5.8.5 on trinix

XZ Utils 5.8.5 from https://tukaani.org/xz/. The release archive
`xz-5.8.5.tar.gz` has SHA-256
`7393bd41ebac79c9817547f27b599a55db5574978f5902453f5a9e6665fec789`.
The vendored files are 0BSD. COPYING describes the upstream distribution
and COPYING.0BSD is the license text. This build uses trinix's getopt_long
and ships no GNU getopt code or helper scripts.

`pkg install xz` provides xz, unxz, xzcat, lzma, unlzma and lzcat.
The names share the same executable build and select the format or
operation through argv[0]. The build puts liblzma in libport.a.
Makefile.trinix and the hand-written config.h select the C implementations
of CRC32, CRC64 and SHA-256, the standard filters and a single worker.
NLS, upstream sandbox back ends and the separate xzdec and lzmainfo
programs are omitted. Trinix's getopt_long expects options before operands.

## Changes to upstream

- sysdefs.h accepts trivm's signed size_t. The build uses trc's byte_char
  mode there, so byte casts and stores use values from 0 through 255.
- tuklib_integer.h reads and writes aligned byte fields explicitly on
  trivm. stream_flags_decoder.c uses four-byte field widths when
  parsing a stream footer.
- check.c, sha256.c and list.c serialize or read CRC and SHA-256 fields
  by byte on trivm. This also covers the SHA-256 index hash.
- file_io.c and file_io.h keep compressed data as one byte per tryte
  and convert the uncompressed side with tbytes(3). State follows an
  input or output file across buffer boundaries. Sparse output is
  disabled on trivm. coder.c keeps forced passthrough in raw trytes.
- (file_io.c skipped fchown while trinix had none; fchown(2) exists
  now and the upstream code is back.)
- hardware.c sets a 24 Mi-tryte compression memory limit by default on
  trivm to fit the process address space. xz can reduce the dictionary
  to meet that limit and reports the adjustment.

The check round-trips Cyrillic text at presets 0 and 2, checks CRC32
and CRC64, tests a good stream and rejects a truncated one, concatenates
two streams for xzcat and the listing, and pipes data in both directions.
The host fixture was made with `xz -0 --check=sha256 -c host.txt`.
Its decompressed output must match host.txt. sbase tar uses xz directly
with `tar -cJf` and `tar -xJf`.
