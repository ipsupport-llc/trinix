# zstd 1.6.0 on trinix

zstd 1.6.0 from https://github.com/facebook/zstd/, release archive
`zstd-1.6.0.tar.gz` with SHA-256
`2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8`.
Upstream dual-licenses the code under BSD-3-Clause and GPL-2.0; this port
takes it under BSD-3-Clause (`LICENSE`). `licenses/zstd.txt` adds the
copyright lines of `threading.[ch]` and `xxhash.[ch]`, which the license
file itself does not name.

`pkg install zstd` provides zstd, unzstd and zstdcat. The three names
are copies of the same executable and select the operation through
argv[0]. Makefile.trinix puts lib/common, lib/compress and
lib/decompress in libport.a and builds the CLI without upstream's
build system. The build is single-threaded and disables assembly,
legacy formats, dictionary training, benchmarks, tracing and the
zlib/lzma/lz4 format back ends. dictBuilder/, tests and the rest of
programs/ are not vendored.

## Changes to upstream

- `zstd_deps.h`, `platform.h` and `xxhash.h` use trc's byte_char and
  int32 modes on trivm: unsigned char is a byte, and exact-width 32-bit
  arithmetic keeps binary wrapping semantics.
- `mem.h` accepts trc as a C99 compiler. On trivm all exact-width memory
  access is explicit little- or big-endian byte access. Native words are
  never loaded from or stored to unaligned byte addresses.
- `error_private.h` treats negative size_t values as errors on trivm.
  Upstream's unsigned-wrap comparison does not describe trivm's signed
  size_t. Dictionary size overflow tests use SIZE_MAX there rather than
  (size_t)-1.
- `bitstream.h` uses an exact-width U64 bit container on trivm and reads
  and writes it as eight little-endian bytes. The container width in the
  rest of the bitstream code no longer comes from sizeof(size_t).
- `xxhash.h` keeps the partial-input buffers of the XXH32 and XXH64
  states as byte arrays on trivm; upstream stores bytes inside arrays of
  hash words. Their four lanes are then read at byte offsets 0, 4, 8
  and 12 (or 0, 8, 16 and 24 for XXH64). Its aligned read helpers use
  the explicit byte reads.
- `fse.h`, `fse_compress.c` and `fse_decompress.c` account for trivm's
  word layout of compression and decoding tables. U16 and U32 each
  occupy one ternary word, so upstream's packed two-entry-per-U32 table
  offsets do not apply. Workspace and output-bound expressions reserve
  the byte sizes the port actually uses. Compression unrolling tests use
  BIT_CONTAINER_SIZE rather than sizeof(U64), since the exact-width
  container is eight output bytes but six trytes in memory.
- `huf.h` and `huf_compress.c` use U64 for Huffman compression elements
  and for their bit container. Huffman codes occupy bit positions above
  what a signed ternary size_t can represent. The compression bit
  positions use that binary width too, since the encoder deliberately
  leaves noise in their high bits and recovers the count with binary
  masks; HUF_getNbBitsFast() must not narrow them to signed size_t.
  HUF_optimalTableLog() carries an explicit validity bit rather than
  upstream's unsigned-wrap sentinel. The compression-table header
  padding follows HUF_CElt.
- `huf_decompress.c` stores the four-byte Huffman table descriptor as
  bytes at the start of HUF_DTable and starts X1 entries after those
  bytes. HUF_FORCE_DECOMPRESS_X1 is set on trivm because the X2 decoder
  depends on packed 32-bit entries. `zstd_decompress.c` and
  `zstd_ddict.c` initialize that byte descriptor explicitly.
- `zstd_decompress_block.c` keeps the sequence-table log in the first
  ZSTD_seqSymbol's baseValue on trivm instead of aliasing the entry as
  two packed U32 header fields. Both built and static tables use that
  representation.
- `zstd_decompress_internal.h` reserves eight overwrite bytes, not
  sizeof(U64), where FSE table construction writes whole 64-bit byte
  fields.
- `zstd_cwksp.h` aligns workspace objects with modulo arithmetic rather
  than power-of-two bit masks. The workspace alignment quantum is 63
  trytes, a multiple of the three-tryte machine word; table allocations
  are padded to it, and workspace estimates count the padding,
  including the long-distance-match hash table in `zstd_ldm.c`.
  Without this, compression contexts placed their block-state arrays on
  misaligned words. The static-context entry points in
  `zstd_compress.c`, `zstd_decompress.c` and `zstd_ddict.c` test for
  trivm word alignment instead of upstream's bitwise 8-byte test.
- `huf_compress.c` and `hist.c` use the same modulo alignment test for
  scratch workspaces. `huf_compress.c` also initializes rankLast with
  assignments on trivm: memset with 0xF0 is a binary wide-word splat
  idiom there, not a way to write the U32 constant 0xF0F0F0F0.
- `zstd_compress.c` replaces the RLE word splat with a byte loop on
  trivm and counts match-length bytes directly in
  `zstd_compress_internal.h`. `zstd_lazy.c` replaces the row-match SWAR
  mask with a byte loop. These tricks require binary power-of-two
  machine words. `zstd_compress_sequences.c` reads the compression
  table's maximum symbol as the U16 object it is, and writes its reverse
  loop without unsigned size_t wraparound, which trivm's signed size_t
  does not have. Its encoding-cost comparisons do not use error codes as
  large positive sentinels on trivm: error codes are negative there, so
  optional default and repeat-table costs carry explicit validity bits.
  Without this, a first block could wrongly select repeat tables.
- `fileio.c` reads uncompressed input with tb_read() and writes
  decompressed output with tb_write()/tb_flush() through the byte view
  in tbytes(3). Compressed streams remain raw bytes, one byte per tryte
  in a file. The content size used for compression is measured through
  the byte view, because st_size counts trytes. Passthrough output is
  raw. Sparse output is disabled on trivm because its zero detection
  depends on native binary words. `fileio_asyncio.[ch]` carries the
  conversion state across write jobs and marks passthrough jobs raw.
  `fileio.c` includes unistd.h for close(2) on trinix.

## What does not work or is left out

Sparse files are always off on trivm. The X2 Huffman decoder and the
fast Huffman decode loops are off, so decompression uses the portable X1
paths. zstdmt and worker options are absent, as are --train, benchmark
mode, legacy zstd formats and compression to or from gzip, xz, lzma and
lz4. The manual is upstream's and still describes some of those omitted
facilities; this section is authoritative for the trinix build. High
compression levels are slow on the emulator, and large windows can ask
for more memory than a small trivm machine has; level 19 is exercised on
inputs through 67,900 bytes.

## Check

The check round-trips Cyrillic text at levels 1 and 19, round-trips 64
copies of it to exercise sequence encoding, decodes once
through unzstd, accepts a good stream with -t, rejects a damaged stream,
decodes two concatenated frames through zstdcat, pipes data through both
compression and decompression, checks -l output, and decompresses a
fixture made by the host's zstd 1.6.0 to exactly the original text. It
also compresses `check.d/skewed.txt` at level 19 and compares the stream
byte for byte with `check.d/skewed.zst.bytes`, made by the host's zstd
1.6.0. That input is 2583 bytes over the letters A-P with Fibonacci
frequencies, which exercises deep Huffman trees and the
optimal-table-depth search. The `.bytes` fixtures are placed on a trivm disk one byte per tryte.

## Static assertions on trivm (2026-12-11)

trc now refuses a negative array size, so zstd's static assertions
(`char[(c) ? 1 : -1]`) bite on trivm. Five were false there:

- `HUF_CTABLE_WORKSPACE_SIZE == sizeof(HUF_buildCTable_wksp_tables)`:
  a real shortfall. A node (U32, U16, two bytes) takes three words and a
  rank position two, so the tables need 5760 trytes, not 3648; huf.h
  sizes the workspace for trivm and the assertion holds as upstream's.
- The sizes of the compression and frame parameters and the offsets in
  ZSTD_Sequence were written as multiples of 4 bytes; on trivm they are
  checked with sizeof(int) and sizeof(unsigned).
- XXH32_canonicalFromHash copied a uint32_t as four bytes; on trivm it
  stores the four big-endian bytes one by one.
