## TRINIX

Install with `pkg install zstd`. Compression and decompression run on
one thread. This build has no legacy-format, dictionary-builder,
multithreaded, assembly, zlib, lzma or lz4 support.

On trivm, zstd reads uncompressed input through the byte view described
in tbytes(3) and writes decompressed output through it. Compressed files
hold one byte per tryte. Use `tfs putb` and `tfs getb` to move compressed
files between the host and a trivm disk image.

## STANDARDS

From zstd 1.6.0. zstd, unzstd and zstdcat are extensions to POSIX.
