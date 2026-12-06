# Included after the main Makefile with TARGET=riscv64.
SD_TEST_DIR = out/test-rv64sd
SD_TEST_KERNEL = $(filter-out $(OSO)/kernel/sdroot.o,$(KERN_OBJ))

$(SD_TEST_DIR)/Image: $(OSO)/kernel/image.o $(SD_TEST_KERNEL) $(SD_TEST_DIR)/guest-kernel.o $(OUT)/tld
	$(TLD) -r -b 0x80200000 -e image_start -o $@ $(filter %.o,$^)
	python3 -c 'import pathlib, struct, sys; p = pathlib.Path(sys.argv[1]); f = p.open("r+b"); f.seek(16); f.write(struct.pack("<Q", p.stat().st_size)); f.close()' $@

$(SD_TEST_DIR)/guest-kernel.o: tests/rv64/sd/guest-kernel.c os/kernel/arch/riscv64/sdroot.c $(OUT)/trc $(OUT)/tas
	$(TRC) -I os/include -o $(SD_TEST_DIR)/guest-kernel.tas $<
	$(TAS) -o $@ $(SD_TEST_DIR)/guest-kernel.tas

$(SD_TEST_DIR)/guest.elf: tests/rv64/sd/guest.c $(OSO)/lib/crt0.o $(OSO)/lib/libc.a
	$(TRC) -I os/include -o $(SD_TEST_DIR)/guest.tas $<
	$(TAS) -o $(SD_TEST_DIR)/guest.o $(SD_TEST_DIR)/guest.tas
	$(PLINK) $(SD_TEST_DIR)/guest.o $(OSO)/lib/libc.a
