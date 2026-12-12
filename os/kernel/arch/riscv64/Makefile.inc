# os/kernel/arch/riscv64/Makefile.inc - riscv64's part of the kernel
# build (the Makefile includes it for TARGET=riscv64).
# The kernel: an ELF64 at 0x80000000. IPv4 and the NIC's driver are
# loadable modules, as on trivm (os/modules, os/modules/arch/riscv64):
# /etc/rc.net loads them with insmod.
KERNEL        = $(OSO)/kernel.elf
# The kernel links to kernel-full.elf (0x80000000, with symbols: the map,
# backtraces); kernel.elf, what goes into a disk's kernel slot, is that
# compressed behind a decompressor linked above the kernel's .bss and
# below the firmware at 0x84000000 (tools/kzip.c, docs/OS.md "Boot").
# The board's Image (below) stays uncompressed.
KERNEL_LINK   = $(OSO)/kernel-full.elf
KERN_STUB_BASE = 0x83000000
SELF_MORE     = tools/kzip.c
$(KERNEL): $(KERNEL_LINK) $(OSO)/kzstub.elf $(OUT)/kzip
	$(OUT)/kzip -o $@ $(OSO)/kzstub.elf $(KERNEL_LINK)
$(OSO)/kzstub.elf: $(OSO)/boot/kzstub.o $(OUT)/tld
	$(TLD) -b $(KERN_STUB_BASE) -e kz_start -o $@ $(OSO)/boot/kzstub.o
KERN_LDFLAGS  =
KERN_BUILTIN  =
KERN_ARCH_C   = board fdt entropy dwmmc sdroot power dma gmacclk pci pcie-jh7110 xhci usb usbkbd keymap usbmouse hidparse usbmsc jh7110crg fbcon pmic thermal nvme jhgpio dwi2c ptcpwm pl022 jhcrypto
KERN_MORE     =
# the firmware (os/boot/riscv64, around os/boot/boot.c): an ELF at
# FW_BASE (bios.c), 64 MiB into RAM, which boots the kernel from the
# disk's slot A or B, as trivm's BIOS does
BOOT          = $(OSO)/bios.elf
MODULES       = yes
$(OSO)/bios.elf: $(OSO)/boot/start.o $(OSO)/boot/bios.o $(OSO)/boot/sbi.o $(OUT)/tld
	$(TLD) -b 0x84000000 -e _start -o $@ $(OSO)/boot/start.o $(OSO)/boot/bios.o $(OSO)/boot/sbi.o
# running it (make run, trinix.sh): trivm -m rv64 starts the firmware,
# which boots the kernel from the disk's slots and starts the other
# harts for it through SBI (trivm -m rv64 KERNEL.elf still runs a kernel,
# with one hart, or a bare program directly); up to 8 harts and an
# optional NIC on the shared gateway (docs/ARCH-PORT.md)
EMU_ARGS      = -m rv64 -d $(DISK) $(BOOT)
HARTS_MAX     = 8
EMU_NET       = yes


# Linux Image entry plus the same kernel objects. tld's static links
# contain absolute pointers, so the two RAM bases need separate links.
RV_VIRT_DIR = $(OSO)/virt
RV_VF2_DIR  = $(OSO)/visionfive2
$(RV_VIRT_DIR)/Image: IMAGE_BASE = 0x80200000
$(RV_VF2_DIR)/Image: IMAGE_BASE = 0x40200000
.SECONDEXPANSION:
$(RV_VIRT_DIR)/Image $(RV_VF2_DIR)/Image: $(OSO)/kernel/image.o $$(KERN_OBJ) $(OUT)/tld
	@mkdir -p $(dir $@)
	$(TLD) -r -b $(IMAGE_BASE) -e image_start -M $(dir $@)kernel.map -o $@.new $(filter %.o,$^)
	python3 -c 'import pathlib, struct, sys; p = pathlib.Path(sys.argv[1]); f = p.open("r+b"); f.seek(16); f.write(struct.pack("<Q", p.stat().st_size)); f.close()' $@.new
	mv $@.new $@

$(OSO)/kernel/image.o: os/kernel/arch/riscv64/image.tas $(OUT)/tas
	@mkdir -p $(dir $@)
	$(TAS) -o $@ $<

.PHONY: rv64virt-files visionfive2-files
rv64virt-files: $(RV_VIRT_DIR)/root.img
visionfive2-files: $(RV_VF2_DIR)/root.img

$(RV_VIRT_DIR)/root.img $(RV_VF2_DIR)/root.img: %/root.img: %/Image buildkernel buildworld $(OUT)/tfs
	MACHINE=riscv64 sh os/mkdisk.sh $@.work
	$(OUT)/tfs put $@.work $(dir $@)kernel.map /boot/kernel.map
	$(if $(filter $(RV_VF2_DIR)/root.img,$@),$(OUT)/tfs put $@.work $(dir $@)kernel.map /usr/lib/visionfive2.map)
	$(if $(filter $(RV_VF2_DIR)/root.img,$@),$(OUT)/tfs put $@.work $(dir $@)Image /usr/lib/visionfive2.Image)
	$(if $(filter $(RV_VF2_DIR)/root.img,$@),printf '127.0.0.1\tlocalhost\n127.0.1.1\ttrinix\n' > $@.hosts && $(OUT)/tfs put $@.work $@.hosts /etc/hosts && rm -f $@.hosts)
	mv $@.work $@
