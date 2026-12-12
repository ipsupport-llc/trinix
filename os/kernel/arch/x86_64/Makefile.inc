# os/kernel/arch/x86_64/Makefile.inc - x86-64's part of the kernel
# build (the Makefile includes it for TARGET=x86_64).
# The kernel: an ELF64 linked at RAM_BASE + 1 MiB (machine.h) and
# loaded at physical 1 MiB (tld's -p; the Multiboot2 header in
# entry.tas says the same for QEMU). IPv4 and the NIC's driver will
# be loadable modules, as on the other machines.
KERNEL        = $(OSO)/kernel.elf
KERN_LDFLAGS  = -b 0x80100000 -p 0x100000
KERN_BUILTIN  =
KERN_MORE     =
KERN_ARCH_C   = virtio vport balloon disk disk_scsi vgacon ps2kbd
# the boot loader (docs/PORT-X86-64.md §1 stage 2): our MBR and
# second stage for a self-booting disk, linked raw at where the
# BIOS and the MBR put them; mkboot.py writes both around a TFS
# image. QEMU -kernel (Multiboot) stays the testing path.
BOOT          = $(OSO)/boot/stage2.bin
$(OSO)/boot/mbr.bin: $(OSO)/boot/mbr.o $(OUT)/tld
	$(TLD) -r -b 0x7C00 -e _start -o $@ $(OSO)/boot/mbr.o
$(OSO)/boot/stage2.bin: $(OSO)/boot/stage2.o $(OSO)/boot/loader.o $(OSO)/boot/mbr.bin $(OUT)/tld
	$(TLD) -r -b 0x20000 -e _start -o $@ $(OSO)/boot/stage2.o $(OSO)/boot/loader.o
MODULES       = yes
# running it: qemu-system-x86_64 -kernel (tests/x86/boot); EMU_ARGS
# is what trinix.sh would say, unused until os/boot/x86_64 exists
EMU_ARGS      = -kernel $(KERNEL) -drive file=$(DISK),if=virtio,format=raw -serial stdio
HARTS_MAX     = 1
EMU_NET       = no
