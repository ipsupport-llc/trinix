# KINSTALL(8)

## NAME

kinstall - install a kernel into the idle kernel slot, on trial

## SYNOPSIS

    kinstall KERNEL [MAP]

## DESCRIPTION

The disk holds two kernels, in slots A and B, and the boot block says
which one boots. **kinstall** writes KERNEL into the slot that is not
running now and makes it the one that boots next, on trial: the
running kernel stays in its slot as the fallback.

1. It reads which slot the running kernel came from
   (`kernel.bootslot`) and takes the other one. When that cannot be
   told, it takes the active slot if that is itself an unconfirmed
   trial, else the other one.
2. It writes the kernel's blocks into that slot through /dev/disk,
   with the kernel's checksum and build id, and has them put on the
   host's disk (fsync(2)).
3. One write of the boot block then makes the slot the active one, in
   state *trial*, with its tries counter at 0, and is put on the
   host's disk too. The new kernel uses the same base tree as the
   running one.
4. With MAP, the kernel's symbol map, it copies MAP to
   /boot/kernel.A.map or /boot/kernel.B.map for insmod(8). Without
   MAP it removes that file, so insmod falls back to /boot/kernel.map.

Reboot to run the new kernel. Before booting a slot on trial the
firmware counts a try; once the system is up, init(8) confirms the
start and the slot becomes good. If the new kernel fails its checksum,
or has not come up after three boots, the firmware marks it bad and
boots the other slot again. The boot menu (Esc while the firmware
waits) can also boot either slot once.

KERNEL is the machine's own kernel format: on trivm a raw-linked TRX
image (`tld -r`), on riscv64 an ELF64 file. kinstall needs root, since
it writes /dev/disk.

## EXIT STATUS

0 when the kernel is installed; 1 when KERNEL is not a kernel, is too
big for a slot, or the disk cannot be read or written, or the disk has
the old boot block with a single kernel; 2 for a wrong command line.

## FILES

- `/dev/disk`: the disk, with the boot block in its first block.
- `/boot/kernel.A.map`, `/boot/kernel.B.map`: each slot's symbols.
- `/proc/bootinfo`: the slots as the firmware found them at boot.

## EXAMPLES

    cd /usr/src && make installkernel     # build and kinstall
    kinstall /tmp/kernel.trx /tmp/kernel.map
    reboot
    sysctl kernel.bootslot                # which slot runs now

## STANDARDS

Not in POSIX; trinix's own. The slots, trial and fallback are
described in /usr/share/doc/reference/OS.md, "Kernel slots A and B",
and in the handbook's 09-boot-and-updates.md. kinstall installs a
kernel alone; a whole update of the base, which also switches the
base tree, is made from outside the running system.

## SEE ALSO

insmod(8), init(8), shutdown(8), sysctl(8), dmesg(8), tld(1),
make(1), disk(4)
