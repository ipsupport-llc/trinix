## TRINIX

Install with `pkg install xz`. Compression and decompression run on
one thread. On trivm, xz reads uncompressed files through the byte view
described in tbytes(3). Compressed files hold one byte per tryte. Use
`tfs putb` and `tfs getb` to move compressed files between the host and
a trivm disk image.

## STANDARDS

From XZ Utils 5.8.5 (0BSD). The xz and lzma commands are extensions
to POSIX.
