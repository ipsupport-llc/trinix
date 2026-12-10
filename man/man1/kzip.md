# KZIP(1)

## NAME

kzip - compress a riscv64 kernel for a disk's kernel slot

## SYNOPSIS

    kzip -o OUT STUB KERNEL

## DESCRIPTION

**kzip** makes the kernel file that goes into a kernel slot on riscv64
(kinstall(8)). KERNEL is the linked kernel, an ELF64 file at its link
address; STUB is the decompressor os/boot/riscv64/kzstub.tas linked at
its own address, above the kernel's end and below the firmware. OUT is
an ELF64 file with one segment at STUB's address: the decompressor, then
a header and the kernel's loaded bytes in the LZ4 block format. Started,
it decompresses the kernel to its link address, clears its .bss and
jumps to its entry with the registers the firmware set.

The kernel's version line is copied into the header uncompressed, so the
build id of a slot (`kinstall -l`, /proc/bootinfo) is read as before.
kzip decompresses what it made and compares it with KERNEL before it
writes OUT, and it refuses a kernel without the KERNEL_SMODE mark, a
stub that would overlap the kernel and its .bss, and a stub without its
`kz_payload` symbol.

/usr/src/Makefile runs it for `make kernel` (the file the host's build
makes, byte for byte). It prints the sizes:

    kzip: 471861 bytes of kernel in 222829 (47%), 223397 bytes with the stub

## EXIT STATUS

0 when OUT is written, 1 on an error.

## FILES

/usr/src/boot/riscv64/kzstub.tas, the decompressor; /boot/kernel.elf,
the installed kernel as kzip made it.

## STANDARDS

trinix's own. The format is LZ4's block format (no frame).

## SEE ALSO

kinstall(8), tld(1); docs/OS.md "Kernel slots A and B"
