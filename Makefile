# trivm - a balanced-ternary computer, its toolchain and the trinix OS.
# Run `make` (or `make help`) for the list of targets.

CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra -Wno-unused-function -std=gnu11
OUT      = out

.DEFAULT_GOAL := help

help:
	@echo "trivm / trinix - what you can do:"
	@echo ""
	@echo "  make run          build what changed, install it into the disk image, boot"
	@echo "  make all          build everything: emulator, toolchain, kernel, world, image"
	@echo ""
	@echo "  make toolchain    host side: trivm emulator, tas, tld, trc, tfs"
	@echo "  make emulator-windows LLVM_MINGW=DIR  the emulator for Windows x64 and arm64 (out/windows/)"
	@echo "  make buildkernel  the trinix kernel (out/kernel.trx) and the BIOS"
	@echo "  make buildworld   libc, /bin, /sbin, the trinix-native toolchain"
	@echo "  make image        create out/disk-MACHINE.img if missing, then install into it"
	@echo "  make install      installkernel + installworld into the existing image"
	@echo "                    (system files only - your files in the image stay)"
	@echo "  make fsck         check the disk image (make fsck FIX=-y repairs it)"
	@echo "  make fresh        throw the image away and make a new one"
	@echo "  make mirror       out/mirror: the packages (make pkgmirror) and the base set"
	@echo "                    sysupdate installs (make baseset), docs/PKG.md"
	@echo "  make buildkernel buildworld TARGET=riscv64"
	@echo "                    the same for trivm -m rv64 (out/riscv64, docs/ARCH-PORT.md);"
	@echo "                    the disk images: out/disk-trivm.img, out/disk-riscv64.img"
	@echo "  make rv64virt visionfive2        SBI kernel and RAM disk, per board"
	@echo ""
	@echo "  make test         every test: trits, ISA, compiler, OS, self-hosting, tty"
	@echo "  make test-quick   only the host-side tests (seconds)"
	@echo "  make archcheck    clang syntax check of everything trc builds (docs/ARCH.md)"
	@echo "  make port-check PORT=NAME   a port's build, licenses, pages and check (docs/PORTING.md)"
	@echo "  make trilm        download and convert TriLM 99M, a ternary language model"
	@echo "                    (nn/trilm; then: ty /usr/share/nn/trilm.ty in trinix)"
	@echo "  make clean        remove out/ (including the disk image)"
	@echo ""
	@echo "  ./trinix.sh       same as 'make run'. Inside: 'help'; Ctrl-] quits,"
	@echo "                    'shutdown' / 'halt' / 'reboot'."
	@echo "  docs/             ARCHITECTURE, ISA, OS, TOOLCHAIN, STATUS, PLAN"

$(OUT):
	@mkdir -p $(OUT)

# ---------------- host toolchain ----------------
EMU      = emulator/src/main.c emulator/src/disk.c emulator/src/tfsmode.c emulator/src/tfs8mode.c emulator/src/host/posix.c $(wildcard emulator/src/trivm/*.c emulator/src/rv64/*.c emulator/src/slirp/*.c)
TFS_HDR  = tools/tfscore.h tools/tfsck.h tools/tfsgrow.h tools/tfsboot.h tools/tfsexport.h os/include/sys/boot.h tools/wio.h
EMUH     = os/modules/inet4/frag.h os/modules/inet4/window.h emulator/src/host.h emulator/src/disk.h $(wildcard emulator/src/*/*.h) os/include/sys/boot.h $(TFS_HDR) tools/tfs.c tools/tfs8.c
TRC_SRC  = $(wildcard tools/trc/*.c tools/trc/trivm/*.c tools/trc/rv64/*.c tools/trc/ir/*.c tools/trc/x86_64/*.c)
TRC_HDR  = $(wildcard tools/trc/*.h tools/trc/*/*.h)
TAS_SRC  = tools/tas/tas.c tools/tas/trivm.c tools/tas/rv64.c tools/tas/rv64d.c tools/tas/rv64f.c tools/tas/x86_64.c tools/tas/x86_64d.c tools/trc/cval.c
TLD_SRC  = tools/tld/tld.c tools/tld/trivm.c tools/tld/rv64.c tools/tld/x86_64.c
TAS_HDR  = tools/tas/tas.h tools/wio.h tools/tas/rv64enc.h tools/tas/x86enc.h tools/trc/cval.h
TLD_HDR  = tools/tld/tld.h tools/tld/tldar.h tools/wio.h tools/tas/rv64enc.h tools/tas/x86enc.h

toolchain: $(OUT)/trivm $(OUT)/tas $(OUT)/tld $(OUT)/trc $(OUT)/tfs $(OUT)/kzip

# the RV64 core's host arithmetic must run as written: no contraction
# into fused operations, no folding across rounding-mode changes
EMU_FP   = emulator/src/rv64/fphost.c
EMU_FPO  = $(OUT)/emulator/src/rv64/fphost.o

$(EMU_FPO): $(EMU_FP) $(EMUH) | $(OUT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -ffp-contract=off -frounding-math -c -o $@ $(EMU_FP)

# one object per source, linked in a fixed (sorted) order: zig cc, given
# all the sources at once, compiles them in parallel and its Mach-O
# linker took the objects as they finished, so two release builds of the
# macOS emulator could lay out code and strings differently
EMU_C    = $(sort $(filter-out $(EMU_FP),$(EMU)))
EMU_O    = $(patsubst %.c,$(OUT)/emu/%.o,$(EMU_C))

$(OUT)/emu/%.o: %.c $(EMUH) | $(OUT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Iemulator/src/trivm -iquote os/include/sys -c -o $@ $<

$(OUT)/trivm: $(EMU_O) $(EMU_FPO) | $(OUT)
	$(CC) $(CFLAGS) -o $@ $(EMU_O) $(EMU_FPO) -lpthread -lm

# the emulator for Windows 10 and later, x64 and arm64: cross-compiled
# with an LLVM MinGW toolchain (LLVM_MINGW = its directory), the host
# layer's Win32 half instead of the POSIX one; one static .exe each
EMU_WIN  = $(filter-out emulator/src/host/posix.c $(EMU_FP),$(EMU)) emulator/src/host/win32.c
WIN_LIBS = -lpthread -lws2_32 -lbcrypt -liphlpapi -ladvapi32
emulator-windows: $(OUT)/windows/x86_64/trivm.exe $(OUT)/windows/aarch64/trivm.exe
$(OUT)/windows/%/trivm.exe: $(EMU_WIN) $(EMU_FP) $(EMUH) emulator/src/host/win32.rc emulator/src/host/win32.manifest | $(OUT)
	@test -n "$(LLVM_MINGW)" || { echo "emulator-windows: set LLVM_MINGW to an llvm-mingw toolchain"; exit 1; }
	@mkdir -p $(dir $@)
	$(LLVM_MINGW)/bin/$*-w64-mingw32-clang -O2 -ffp-contract=off -frounding-math -c -o $(dir $@)fphost.o $(EMU_FP)
	$(LLVM_MINGW)/bin/$*-w64-mingw32-windres -O coff -o $(dir $@)win32.res.o emulator/src/host/win32.rc
	$(LLVM_MINGW)/bin/$*-w64-mingw32-clang -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 -Iemulator/src/trivm -iquote os/include/sys -static \
	    -o $@ $(EMU_WIN) $(dir $@)fphost.o $(dir $@)win32.res.o $(WIN_LIBS)
.PHONY: emulator-windows


$(OUT)/trc: $(TRC_SRC) $(TRC_HDR) | $(OUT)
	$(CC) $(CFLAGS) -o $@ $(TRC_SRC)

$(OUT)/tas: $(TAS_SRC) $(TAS_HDR) | $(OUT)
	$(CC) $(CFLAGS) -o $@ $(TAS_SRC)

$(OUT)/tld: $(TLD_SRC) $(TLD_HDR) | $(OUT)
	$(CC) $(CFLAGS) -o $@ $(TLD_SRC)

$(OUT)/tfs: tools/tfs.c tools/tfs8.c $(TFS_HDR) | $(OUT)
	$(CC) $(CFLAGS) -o $@ tools/tfs.c tools/tfs8.c

# a compressed riscv64 kernel for the disk's slots (tools/kzip.c)
$(OUT)/kzip: tools/kzip.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ tools/kzip.c

$(OUT)/test_tri: emulator/tests/test_tri.c emulator/src/trivm/tri.c | $(OUT)
	$(CC) $(CFLAGS) -Iemulator/src/trivm -o $@ emulator/tests/test_tri.c emulator/src/trivm/tri.c

# sqlite3 for the host from ports/sqlite: what the sqlite suites compare
# trinix's sqlite3 with (the same version, whatever the host installed)
$(OUT)/sqlite3-host: ports/sqlite/shell.c ports/sqlite/sqlite3.c ports/sqlite/sqlite3.h | $(OUT)
	$(CC) -O1 -w -DSQLITE_THREADSAFE=0 -o $@ ports/sqlite/shell.c ports/sqlite/sqlite3.c -lm

# the RV64 core's CSR instructions on mip (emulator/tests/test_rv64csr.c),
# with the emulator's sources but its main
$(OUT)/test_rv64csr: emulator/tests/test_rv64csr.c $(EMU) $(EMUH) $(EMU_FPO) | $(OUT)
	$(CC) $(CFLAGS) -Iemulator/src/rv64 -Iemulator/src -Iemulator/src/trivm -iquote os/include/sys -o $@ \
	  emulator/tests/test_rv64csr.c $(filter-out emulator/src/main.c emulator/src/rv64/main.c emulator/src/trivm/main.c $(EMU_FP),$(EMU)) $(EMU_FPO) -lpthread -lm

# ---------------- trinix: kernel, libc, programs ----------------
# One set of rules and lists for every machine, as the BSDs build
# theirs: `make buildkernel buildworld TARGET=riscv64` builds the same
# system for another machine (docs/ARCH.md). trivm is the default.
# The machine's own part of the lists is in os/kernel/arch/MACHINE/
# Makefile.inc and os/lib/arch/MACHINE/Makefile.inc; its objects go to
# a directory of their own: $(OUT)/os for trivm, $(OUT)/MACHINE else.
TARGET  ?= trivm
MACHINE  = $(TARGET)
ifeq ($(wildcard os/kernel/arch/$(MACHINE)/Makefile.inc),)
$(error unknown TARGET $(TARGET): no os/kernel/arch/$(MACHINE))
endif
ifeq ($(TARGET),trivm)
OSO      = $(OUT)/os
X        = trx
else
OSO      = $(OUT)/$(MACHINE)
X        = elf
endif
TRC      = $(OUT)/trc --target=$(TARGET) -I os/include
TAS      = $(OUT)/tas --target=$(TARGET)
TLD      = $(OUT)/tld --target=$(TARGET)
# each machine's own disk image, kept between runs (your files stay):
# out/disk-MACHINE.img, with its install stamp out/.installed-MACHINE
DISK     = $(OUT)/disk-$(MACHINE).img
INSTALLED = $(OUT)/.installed-$(MACHINE)
include os/kernel/arch/$(MACHINE)/Makefile.inc
include os/lib/arch/$(MACHINE)/Makefile.inc
OSHDRS   = $(wildcard os/include/*.h os/include/*/*.h os/include/arch/*/*.h os/lib/*.h os/bin/*/*.h) os/kernel/kernel.h os/kernel/klimits.h os/kernel/net.h $(wildcard os/kernel/arch/*/*.h)
# libc's C files (the machine's from os/lib/arch/MACHINE when it has
# them); LIBC_ASM, LIBC_SKIP (names that are another machine's) and
# LIBC_MORE (names only this machine has) come from its Makefile.inc
LIBC_ALL = string ctype progname bsd wctype stdlib stdio printf pthread unix unix2 crypt time signal mman sem spawn ftw wordexp pwd posix syslog libgen locale strings glob regex rt rt64 fp math termcap tfconv fpconv tbytes tnn tlm tlmtok tlmpar socket tyrt tyfmt tylist tystr tylib tylm tyexc tybytes tynet tyio tyhttp tygc tydict tyfile tyos typroc tyjson tyterm tywidgets tytime tyrandom tyenv scanf utmpx ifaddrs
LIBC_C   = $(filter-out $(LIBC_SKIP),$(LIBC_ALL)) $(LIBC_MORE)
LIBC_OBJ = $(patsubst %,$(OSO)/lib/%.o,$(LIBC_ASM) $(LIBC_C))
KERN_C   = main bootinfo mem pmap mmap proc thread trap mtrap exec binfmt bio fs fsgrow fsdir file fd ktab tty pty sysfile sysproc flock fifo signal sigctl jail dev blkdev devfs random procfs mdev sysctl core smp module net netdev netlock netio bpf usock vt mouse kqueue $(KERN_ARCH_C) $(KERN_BUILTIN)
KERN_OBJ = $(OSO)/kernel/entry.o $(patsubst %,$(OSO)/kernel/%.o,$(KERN_C)) $(KERN_MORE)
# the same links as source paths, in link order, for os/gensrcmk.sh (the
# build inside trinix): a name's source is NAME.tas or NAME.c in the
# first of the directories that has one
srcof    = $(foreach n,$(2),$(firstword $(foreach d,$(1),$(wildcard $(d)/$(n).tas $(d)/$(n).c))))
LIBC_SRC = $(call srcof,os/lib os/lib/arch/$(MACHINE) tools/trc,$(LIBC_ASM) $(LIBC_C))
CRT0_SRC = $(call srcof,os/lib/arch/$(MACHINE),crt0)
KERN_SRC = $(call srcof,os/kernel os/kernel/arch/$(MACHINE),entry $(KERN_C)) $(if $(KERN_MORE),$(call srcof,os/lib/arch/$(MACHINE),rt))
ifneq ($(words $(LIBC_SRC) $(KERN_SRC)),$(words $(LIBC_OBJ) $(KERN_OBJ)))
$(error a libc or kernel source is missing: $(LIBC_SRC) $(KERN_SRC))
endif
MULTIBINS = $(sort $(patsubst os/bin/%/,%,$(dir $(wildcard os/bin/*/*.c))))
BINS     = $(patsubst os/bin/%.c,%,$(wildcard os/bin/*.c)) $(MULTIBINS)
TESTS    = $(patsubst os/tests/%.c,%,$(wildcard os/tests/*.c))
SBINS    = init qemu-ga kinstall login mount fdisk insmod rmmod nologin syslogd jail jls jexec mkjail bootfat vtfont chvt kbdmap pfctl dhcpd dnsfwd newfs_msdos moused gpioctl i2c boardinfo pwm spi
# modules: generic ones in os/modules, the machine's drivers in
# os/modules/arch/trivm; the objects all go to $(OSO)/modules
MODS     = $(patsubst os/modules/%.c,%,$(wildcard os/modules/*.c))
MODS_MD  = $(patsubst os/modules/arch/$(MACHINE)/%.c,%,$(wildcard os/modules/arch/$(MACHINE)/*.c))
MODOBJS  = $(if $(filter yes,$(MODULES)),$(patsubst %,$(OSO)/modules/%.o,$(MODS) $(MODS_MD)))
PROGS    = $(patsubst %,$(OSO)/bin/%.$(X),$(BINS)) $(patsubst %,$(OSO)/sbin/%.$(X),$(SBINS)) \
           $(patsubst %,$(OSO)/tests/%.$(X),$(TESTS))
include $(wildcard ports/*/Makefile.trinix)
PORTS    = $(patsubst ports/%/,%,$(dir $(wildcard ports/*/Makefile.trinix)))
PORTHDRS = $(wildcard ports/*/*.h ports/*/*/*.h)
PORTPROGS = $(foreach p,$(PORTS),$(patsubst %,$(OSO)/ports/$(p)/%.$(X),$($(p)_PROGS)))
# packages (docs/PKG.md): the programs of pkg/src/NAME, built like a
# port's and packaged by pkg/mkmirror.py (not installed in the base);
# pkg itself, a Tryton program (pkg/pkg.ty), is in the base as /bin/pkg
PKGSRC   = $(patsubst pkg/src/%/,%,$(sort $(dir $(wildcard pkg/src/*/*.c))))
PKGPROGS = $(foreach p,$(PKGSRC),$(OSO)/pkg/$(p)/$(p).$(X))
PKGBIN   = $(OSO)/pkg/pkg.$(X)
# sysweb: a Tryton program in the base (like pkg), built by the host's ty
PROGS    += $(OSO)/sbin/sysweb.$(X)
# packages written in Tryton: pkg/src/NAME/NAME.ty, built as pkg itself is
TYPKGSRC = $(filter-out games,$(patsubst pkg/src/%/,%,$(sort $(dir $(wildcard pkg/src/*/*.ty)))))
PKGPROGS += $(foreach p,$(TYPKGSRC),$(OSO)/pkg/$(p)/$(p).$(X))
# the games package: one program per game its recipe names (file =
# bin/NAME); the other .ty files in pkg/src/games are modules they share
GAMES    = $(shell sed -n 's|^file = bin/\([^ ]*\) .*|\1|p' pkg/recipes/games.recipe)
PKGPROGS += $(foreach g,$(GAMES),$(OSO)/pkg/games/$(g).$(X))
RELEASE  := $(shell cat os/release)
# trc for trinix: on trivm without the binary back ends, which are plain
# C, not the subset that means the same on a ternary machine
# (tools/trc/nobin/stubs.c, docs/TOOLCHAIN.md)
TRC_MSRC  = $(if $(filter trivm,$(MACHINE)),$(filter-out tools/trc/rv64/% tools/trc/ir/% tools/trc/x86_64/%,$(TRC_SRC)) tools/trc/nobin/stubs.c,$(TRC_SRC))
TRC_GUEST = $(patsubst tools/trc/%.c,$(OSO)/usr/trc/%.o,$(TRC_MSRC))
TAS_GUEST = $(patsubst tools/%.c,$(OSO)/usr/tas.d/%.o,$(TAS_SRC))
TLD_GUEST = $(patsubst tools/%.c,$(OSO)/usr/tld.d/%.o,$(TLD_SRC))
SELF_C   = tools/fsck.c tools/newfs.c $(SELF_MORE)
SELF     = $(patsubst tools/%.c,$(OSO)/usr/%.$(X),$(SELF_C)) $(OSO)/usr/tas.$(X) $(OSO)/usr/tld.$(X) $(OSO)/usr/trc.$(X)
# a program links crt0, its objects and libc (the machine's base address)
PLINK    = $(TLD) $(PROG_LDFLAGS) -o $@ $(OSO)/lib/crt0.o

# the manual (man(7)): man/manN/*.md are ours; the ports' own troff
# pages (NAME_MAN in their Makefile.trinix) become pages of the same
# shape in $(OUT)/man, for every machine, with PAGE.trinix.md beside each
PORTMAN  = $(foreach p,$(PORTS),$(addprefix ports/$(p)/,$($(p)_MAN)))
MANSTAMP = $(OUT)/man/.stamp

.PHONY: rv64virt visionfive2 rv64-board-files
rv64virt visionfive2: rv64-board-files
rv64-board-files:
	$(MAKE) TARGET=riscv64 $(addsuffix -files,$(filter rv64virt visionfive2,$(MAKECMDGOALS)))

buildkernel: $(KERNEL) $(BOOT)
buildworld: $(OSO)/lib/libc.a $(OSO)/lib/crt0.o $(PROGS) $(SELF) $(PORTPROGS) $(MODOBJS) $(PKGPROGS) $(PKGBIN) $(OSO)/src.mk $(MANSTAMP)

$(MANSTAMP): man/troff2md.py $(PORTMAN) $(addsuffix .trinix.md,$(PORTMAN))
	@mkdir -p $(OUT)/man
	python3 man/troff2md.py $(OUT)/man $(PORTMAN)
	@touch $@

# kernel modules: compiled against the kernel's headers, linked by insmod
MODHDRS  = os/kernel/kernel.h os/kernel/klimits.h os/kernel/net.h $(wildcard os/kernel/arch/*/*.h) $(wildcard os/modules/*.h os/modules/*/*.h) $(wildcard os/include/*.h os/include/*/*.h os/include/arch/*/*.h)
define MODULE_CC
	@mkdir -p $(dir $@)
	$(TRC) -I os/kernel -o $(@:.o=.tas) $<
	$(TAS) -o $@ $(@:.o=.tas)
endef
$(patsubst %,$(OSO)/modules/%.o,$(MODS)): $(OSO)/modules/%.o: os/modules/%.c $(MODHDRS) $(OUT)/trc $(OUT)/tas
	$(MODULE_CC)
$(patsubst %,$(OSO)/modules/%.o,$(MODS_MD)): $(OSO)/modules/%.o: os/modules/arch/$(MACHINE)/%.c $(MODHDRS) $(OUT)/trc $(OUT)/tas
	$(MODULE_CC)

$(OSO)/%.tas: os/%.c $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

# hand-written string functions: os/lib/arch/trivm/string_s.tas (under
# another name than string.c, so string.o can only come from string.c)
# shared with trc (real literals): one source, compiled into both;
# tfconv for trivm's ternary floats, bfconv for IEEE ones
$(OSO)/lib/tfconv.tas $(OSO)/lib/bfconv.tas: $(OSO)/lib/%.tas: tools/trc/%.c $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/%.o: $(OSO)/%.tas $(OUT)/tas
	$(TAS) -o $@ $<

$(OSO)/%.o: os/%.tas $(OUT)/tas
	@mkdir -p $(dir $@)
	$(TAS) -o $@ $<

# the machine's own sources (docs/ARCH.md, step B): os/kernel/arch/MACHINE
# and os/boot/MACHINE, objects flat in $(OSO)/kernel and $(OSO)/boot
$(OSO)/kernel/%.tas: os/kernel/arch/$(MACHINE)/%.c $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/kernel/%.o: os/kernel/arch/$(MACHINE)/%.tas $(OUT)/tas
	@mkdir -p $(dir $@)
	$(TAS) -o $@ $<

# libc's machine part (step C1): os/lib/arch/MACHINE, objects in $(OSO)/lib
$(OSO)/lib/%.tas: os/lib/arch/$(MACHINE)/%.c $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/lib/%.o: os/lib/arch/$(MACHINE)/%.tas $(OUT)/tas
	@mkdir -p $(dir $@)
	$(TAS) -o $@ $<

$(OSO)/boot/%.tas: os/boot/$(MACHINE)/%.c os/boot/boot.c $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/boot/%.o: os/boot/$(MACHINE)/%.tas $(OUT)/tas
	@mkdir -p $(dir $@)
	$(TAS) -o $@ $<

# /usr/src/Makefile for building inside trinix (os/gensrcmk.sh)
$(OSO)/src.mk: os/gensrcmk.sh Makefile $(LIBC_SRC) $(KERN_SRC) $(SELF_C) $(TAS_SRC) $(TLD_SRC) $(TRC_MSRC) $(wildcard os/bin/*.c os/bin/*/* os/tests/*.c)
	@mkdir -p $(dir $@)
	LIBC_SRC="$(LIBC_SRC)" CRT0_SRC="$(CRT0_SRC)" KERN_SRC="$(KERN_SRC)" SBINS="$(SBINS)" \
	TOOL_SRC="$(SELF_C)" TAS_SRC="$(TAS_SRC)" TLD_SRC="$(TLD_SRC)" TRC_SRC="$(TRC_MSRC)" \
	MACHINE="$(MACHINE)" KERN_LDFLAGS="$(KERN_LDFLAGS)" KERN_STUB_BASE="$(KERN_STUB_BASE)" sh os/gensrcmk.sh > $@

$(OSO)/lib/libc.a: $(LIBC_OBJ) $(OUT)/tld
	$(TLD) -A $@ $(LIBC_OBJ)

$(OSO)/bin/%.$(X): $(OSO)/bin/%.o $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $< $(OSO)/lib/libc.a

# Multi-file programs use explicit targets so a former standalone
# object cannot win the implicit rule search after a source move.
define BIN_RULE
$(OSO)/bin/$(1).$(X): Makefile os/bin/$(1)/ $(patsubst os/%.c,$(OSO)/%.o,$(wildcard os/bin/$(1)/*.c)) $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$$(PLINK) $$(filter %.o,$$(filter-out $(OSO)/lib/crt0.o,$$^)) $(OSO)/lib/libc.a
endef
$(foreach b,$(MULTIBINS),$(eval $(call BIN_RULE,$(b))))

# ports: ports/NAME/Makefile.trinix sets NAME_PROGS (each from PROG.c)
# and NAME_LIBSRC (shared sources, linked from the archive libport.a)
$(OSO)/ports/%.tas: ports/%.c $(OSHDRS) $(PORTHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -I $(dir $<) -o $@ $<

define PORT_RULES
$(OSO)/ports/$(1)/libport.a: $(patsubst %.c,$(OSO)/ports/$(1)/%.o,$($(1)_LIBSRC))
	@mkdir -p $$(dir $$@)
	$(TLD) -A $$@ $$^
$(OSO)/ports/$(1)/%.$(X): $(OSO)/ports/$(1)/%.o $(if $($(1)_LIBSRC),$(OSO)/ports/$(1)/libport.a) $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(TLD) $(PROG_LDFLAGS) -o $$@ $(OSO)/lib/crt0.o $$< $(if $($(1)_LIBSRC),$(OSO)/ports/$(1)/libport.a) $(OSO)/lib/libc.a
endef
$(foreach p,$(PORTS),$(eval $(call PORT_RULES,$(p))))

define PKG_RULES
$(OSO)/pkg/$(1)/%.tas: pkg/src/$(1)/%.c $(wildcard pkg/src/$(1)/*.h) $(OSHDRS) $(OUT)/trc
	@mkdir -p $$(dir $$@)
	$(TRC) -o $$@ $$<
$(OSO)/pkg/$(1)/$(1).$(X): $(patsubst pkg/src/$(1)/%.c,$(OSO)/pkg/$(1)/%.o,$(wildcard pkg/src/$(1)/*.c)) $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$$(PLINK) $$(filter-out $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld,$$^) $(OSO)/lib/libc.a
endef
$(foreach p,$(PKGSRC),$(eval $(call PKG_RULES,$(p))))

# pkg: the host's ty turns pkg/pkg.ty into C, trc and tas build it for
# the machine, and it links SQLite and the crypto port (hashlib, Ed25519)
# as ty -c does inside trinix
$(OUT)/ty-host: $(wildcard os/bin/ty/*.c os/bin/ty/*.h) os/include/tytext.h | $(OUT)
	$(CC) -O1 -w -o $@ $(filter %.c,$^)
# a Tryton program's C depends on every module it may import: the .ty
# and .py files beside it, where ty looks first (docs/TRYTON.md); pkg/
# also holds host scripts, so for pkg itself pkg.ty and its pkg_*.py
TYMODS = $(wildcard $(1)/*.ty $(1)/*.py)
$(OSO)/pkg/pkg.c: pkg/pkg.ty $(wildcard pkg/pkg_*.py) $(OUT)/ty-host
	@mkdir -p $(dir $@)
	$(OUT)/ty-host -C pkg/pkg.ty > $@.tmp && mv $@.tmp $@
$(OSO)/pkg/pkg.tas: $(OSO)/pkg/pkg.c $(OSHDRS) $(OUT)/trc
	$(TRC) -o $@ $<
$(PKGBIN): $(OSO)/pkg/pkg.o $(OSO)/ports/sqlite/libsqlite3.a $(OSO)/ports/tls/libtls.a $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $< $(OSO)/ports/sqlite/libsqlite3.a $(OSO)/ports/tls/libtls.a $(OSO)/lib/libc.a
# a Tryton package links the TLS library, as ty -c does for ssl and https
define TYPKG_RULES
$(OSO)/pkg/$(1)/$(1).c: pkg/src/$(1)/$(1).ty $(call TYMODS,pkg/src/$(1)) $(OUT)/ty-host
	@mkdir -p $$(dir $$@)
	$(OUT)/ty-host -C $$< > $$@.tmp && mv $$@.tmp $$@
$(OSO)/pkg/$(1)/$(1).tas: $(OSO)/pkg/$(1)/$(1).c $(OSHDRS) $(OUT)/trc
	$(TRC) -o $$@ $$<
$(OSO)/pkg/$(1)/$(1).$(X): $(OSO)/pkg/$(1)/$(1).o $(OSO)/ports/tls/libtls.a $(OSO)/ports/gzip/libz.a $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$$(PLINK) $$< $(OSO)/ports/tls/libtls.a $(OSO)/ports/gzip/libz.a $(OSO)/lib/libc.a
endef
$(foreach p,$(TYPKGSRC),$(eval $(call TYPKG_RULES,$(p))))
define GAME_RULES
$(OSO)/pkg/games/$(1).c: pkg/src/games/$(1).ty $(call TYMODS,pkg/src/games) $(OUT)/ty-host
	@mkdir -p $$(dir $$@)
	$(OUT)/ty-host -C $$< > $$@.tmp && mv $$@.tmp $$@
$(OSO)/pkg/games/$(1).tas: $(OSO)/pkg/games/$(1).c $(OSHDRS) $(OUT)/trc
	$(TRC) -o $$@ $$<
$(OSO)/pkg/games/$(1).$(X): $(OSO)/pkg/games/$(1).o $(OSO)/ports/tls/libtls.a $(OSO)/ports/gzip/libz.a $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$$(PLINK) $$< $(OSO)/ports/tls/libtls.a $(OSO)/ports/gzip/libz.a $(OSO)/lib/libc.a
endef
$(foreach g,$(GAMES),$(eval $(call GAME_RULES,$(g))))

# the package mirror for this machine: out/mirror (docs/PKG.md), which
# install.sh takes the default packages from and trinix.sh serves:
# pkgmirror the packages, baseset the base set (sysupdate's: pkg/mkbase.py
# takes it from a new image), mirror both
MIRROR_STAMP = $(OSO)/.mirror
BASE_STAMP = $(OSO)/.baseset
pkgmirror: $(MIRROR_STAMP)
baseset: $(BASE_STAMP)
mirror: $(MIRROR_STAMP) $(BASE_STAMP)
$(MIRROR_STAMP): $(PKGPROGS) $(PORTPROGS) $(MANSTAMP) $(wildcard man/*/*.md) $(OUT)/tfs pkg/mkmirror.py pkg/ed25519.py os/release $(wildcard pkg/recipes/*.recipe pkg/src/*/*)
	python3 pkg/mkmirror.py --machine $(MACHINE)
	@touch $@
$(BASE_STAMP): $(MIRROR_STAMP) $(KERNEL) $(BOOT) $(PROGS) $(SELF) $(PORTPROGS) $(MODOBJS) $(PKGBIN) $(OSO)/lib/libc.a $(OSO)/lib/crt0.o \
                   $(OUT)/tfs os/mkdisk.sh os/install.sh pkg/mkbase.py os/codename $(MANSTAMP) $(wildcard os/include/*.h os/include/sys/*.h os/include/arch/*/*.h os/etc/* os/etc/*/* os/share/*/* os/share/*/*/* docs/*.md docs/handbook/*.md man/*/*.md ports/*/install.trinix nn/*.tnn nn/*.txt nn/trilm/*.ty licenses/*)
	python3 pkg/mkbase.py --machine $(MACHINE)
	@touch $@
.PHONY: mirror pkgmirror baseset

# sysweb (sbin/sysweb.ty): ty makes the C (its modules are the system's,
# found through TRYTONPATH), trc and tas build it for the machine
$(OSO)/sbin/sysweb.c: os/sbin/sysweb.ty $(wildcard os/share/tryton/*.py) $(OUT)/ty-host
	@mkdir -p $(dir $@)
	TRYTONPATH=$(CURDIR)/os/share/tryton $(OUT)/ty-host -C $< > $@.tmp && mv $@.tmp $@
$(OSO)/sbin/sysweb.tas: $(OSO)/sbin/sysweb.c $(OSHDRS) $(OUT)/trc
	$(TRC) -o $@ $<
$(OSO)/sbin/%.$(X): $(OSO)/sbin/%.o $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $< $(OSO)/lib/libc.a

$(OSO)/tests/%.$(X): $(OSO)/tests/%.o $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $< $(OSO)/lib/libc.a

# the toolchain compiled by trc for trinix (self-hosting)
$(OSO)/usr/%.tas: tools/%.c tools/wio.h tools/tfscore.h tools/tfsck.h $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/usr/trc/%.tas: tools/trc/%.c $(TRC_HDR) $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/usr/trc.$(X): $(TRC_GUEST) $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $(TRC_GUEST) $(OSO)/lib/libc.a

# tas and tld: a core and a part per target (docs/TOOLCHAIN.md)
$(OSO)/usr/tas.d/%.tas: tools/%.c $(TAS_HDR) $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/usr/tld.d/%.tas: tools/%.c $(TLD_HDR) $(OSHDRS) $(OUT)/trc
	@mkdir -p $(dir $@)
	$(TRC) -o $@ $<

$(OSO)/usr/tas.$(X): $(TAS_GUEST) $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $(TAS_GUEST) $(OSO)/lib/libc.a

$(OSO)/usr/tld.$(X): $(TLD_GUEST) $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $(TLD_GUEST) $(OSO)/lib/libc.a

$(OSO)/usr/%.$(X): $(OSO)/usr/%.o $(OSO)/lib/crt0.o $(OSO)/lib/libc.a $(OUT)/tld
	$(PLINK) $< $(OSO)/lib/libc.a

# the BIOS: linked raw at 3^14 (BIOS_BASE in os/boot/trivm/bios.c), far above
# any kernel, which loads from 2187 up
$(OUT)/bios.trx: $(OSO)/boot/start.o $(OSO)/boot/bios.o $(OUT)/tld
	$(TLD) -r -b 4782969 -e _start -o $@ $(OSO)/boot/start.o $(OSO)/boot/bios.o

# os/kernel/version.h: the release (os/release) and the build id from git, rewritten only
# when it changes so the kernel is not rebuilt for nothing
os/kernel/version.h: FORCE
	@n=$$(git rev-list --count HEAD 2>/dev/null || echo 0); \
	 h=$$(git rev-parse --short HEAD 2>/dev/null || echo unknown); \
	 d=$$(git log -1 --format=%cd --date=format:'%a %b %d %Y' 2>/dev/null); \
	 [ -n "$$(git status --porcelain -- os tools emulator 2>/dev/null)" ] && h="$$h+"; \
	 printf '/* version.h - generated by make from git and os/release; do not edit */\n#define TRINIX_RELEASE "%s"\n#define TRINIX_BUILD "#%s %s %s"\n' "$$(cat os/release)" "$$n" "$$h" "$$d" > $@.tmp; \
	 cmp -s $@.tmp $@ || mv $@.tmp $@; rm -f $@.tmp
FORCE:
.PHONY: FORCE
$(OSO)/kernel/procfs.tas $(OSO)/kernel/sysctl.tas $(OSO)/kernel/main.tas: os/kernel/version.h
ifeq ($(TARGET),riscv64)
$(OSO)/kernel/bootinfo.tas: os/kernel/version.h
endif

# the linked kernel; a machine may make $(KERNEL) from it (riscv64: compressed)
KERNEL_LINK ?= $(KERNEL)
$(KERNEL_LINK): $(KERN_OBJ) $(OUT)/tld
	$(TLD) $(KERN_LDFLAGS) -e _start -M $(OSO)/kernel.map -o $@ $(KERN_OBJ)

# ---------------- disk image ----------------
# The same for every machine (TARGET): made by os/mkdisk.sh when missing,
# else installed into by os/install.sh, which keeps your files.
image: $(INSTALLED)

$(INSTALLED): $(KERNEL) $(BOOT) $(PROGS) $(SELF) $(PORTPROGS) $(MODOBJS) $(PKGBIN) $(MIRROR_STAMP) $(OSO)/lib/libc.a $(OSO)/lib/crt0.o \
                   $(OUT)/tfs os/mkdisk.sh os/install.sh $(MANSTAMP) $(wildcard os/include/*.h os/include/sys/*.h os/include/arch/*/*.h os/etc/* os/share/*/* os/share/*/*/* docs/*.md docs/handbook/*.md man/*/*.md ports/*/install.trinix nn/*.tnn nn/*.txt)
	@if pgrep -f "[t]rivm .*-d $(DISK)( |$$)" >/dev/null; then \
	   echo "$(DISK) is in use by a running trivm: not installing into it (quit it first, Ctrl-])"; exit 1; fi
	@if [ ! -f $(DISK) ]; then echo "creating $(DISK)"; MACHINE=$(MACHINE) sh os/mkdisk.sh $(DISK); \
	 else echo "installing into $(DISK)"; MACHINE=$(MACHINE) sh os/install.sh $(DISK) $@; fi
	@touch $@

install: buildkernel buildworld $(OUT)/tfs
	@if pgrep -f "[t]rivm .*-d $(DISK)( |$$)" >/dev/null; then echo "$(DISK) is in use by a running trivm: quit it first (Ctrl-])"; exit 1; fi
	MACHINE=$(MACHINE) sh os/install.sh $(DISK)
	@touch $(INSTALLED)

# a kernel alone: into a boot slot where the machine has them (trivm);
# elsewhere the whole install
ifeq ($(TARGET),trivm)
installkernel: buildkernel $(OUT)/tfs
	$(OUT)/tfs kernel $(DISK) $(OUT)/kernel.trx $(OSO)/kernel.map
else
installkernel: install
endif

installworld: install

# check the image (FIX=-y repairs); refuses while an emulator uses it
fsck: $(OUT)/tfs
	@if pgrep -f "[t]rivm .*-d $(DISK)( |$$)" >/dev/null; then echo "fsck: $(DISK) is in use by a running trivm; quit it first (Ctrl-])"; exit 1; fi
	$(OUT)/tfs fsck $(DISK) $(FIX)

fresh:
	rm -f $(DISK) $(INSTALLED)
	$(MAKE) -s image

all: toolchain buildkernel buildworld image

run: all
	$(OUT)/trivm $(EMU_ARGS)

# what trinix.sh needs to know of the machine (shell assignments)
machine-vars:
	@echo "DISK='$(DISK)' INSTALLED='$(INSTALLED)' EMU_ARGS='$(EMU_ARGS)' HARTS_MAX='$(HARTS_MAX)' EMU_NET='$(EMU_NET)'"

# ---------------- tests ----------------
test-quick: toolchain $(OUT)/test_tri archcheck
	$(OUT)/test_tri
	tests/isa/run.sh
	tests/cc/run.sh
	sh tests/tools/run.sh
	sh tests/arch/tern.sh

# clang -fsyntax-only over every file trc compiles, with the known errors
# in tests/arch/clang-allow.txt (docs/ARCH.md step 0.2); skipped without
# clang. procfs.c needs the generated version.h.
archcheck: os/kernel/version.h
	@MAKE="$(MAKE)" sh tests/arch/clang.sh

# make port-check PORT=NAME: what a port's pull request must pass before
# review (docs/PORTING.md): the build for every machine, the licenses,
# the manual's shape, and the port's own check (tests/ports) in trinix
# on trivm and riscv64
.PHONY: port-check
port-check: toolchain
	@[ -n "$(PORT)" ] && [ -f ports/$(PORT)/Makefile.trinix ] || { echo "usage: make port-check PORT=NAME (ports/NAME/Makefile.trinix)"; exit 2; }
	@for m in trivm riscv64 x86_64; do echo "port-check: building for $$m"; \
	  $(MAKE) --no-print-directory -s buildkernel buildworld TARGET=$$m > $(OUT)/port-check.$$m.log 2>&1 || \
	  { echo "FAIL port-check: the build for $$m (log $(OUT)/port-check.$$m.log)"; exit 1; }; done
	@python3 -I licenses/check.py
	@python3 -I tests/man/shape.py man $(OUT)/man
	@sh tests/ports/run.sh trivm $(PORT) && sh tests/ports/run.sh riscv64 $(PORT)
	@echo "ok   port-check: $(PORT)"

# all suites run in parallel (tests/run-all.sh). Tests build their own
# disk images and never touch $(DISK), which may be in use.
# TEST_SET=trivm, riscv64 or x86_64 (tests/run-all.sh, CI's jobs)
# builds only the machine its share of the suites runs on
ifeq ($(TEST_SET),riscv64)
test: toolchain $(OUT)/test_rv64csr
else ifeq ($(TEST_SET),x86_64)
test: toolchain
else
test: toolchain buildkernel buildworld pkgmirror $(OUT)/test_tri $(OUT)/test_rv64csr $(OUT)/sqlite3-host
endif
	@# the QEMU virt Image too: rv64virt, rv64usb and rv64vt all boot it,
	@# and three suites making it at once race on its Image.new
	@if [ "$(TEST_SET)" = riscv64 ] || [ -z "$(TEST_SET)" ] || [ "$(TEST_SET)" = all ]; then $(MAKE) --no-print-directory -s buildkernel buildworld pkgmirror $(OUT)/riscv64/virt/Image TARGET=riscv64; \
	 elif [ "$(TEST_SET)" = trivm ]; then $(MAKE) --no-print-directory -s buildkernel TARGET=riscv64; fi   # launcher grows a riscv64 disk
	@# rv64iperf3 puts a trivm beside the riscv64: it installs from both
	@# mirrors, and the trivm disk needs the trivm kernel
	@if [ "$(TEST_SET)" = riscv64 ]; then $(MAKE) --no-print-directory -s buildkernel buildworld pkgmirror; fi
	@if [ "$(TEST_SET)" = x86_64 ] || [ -z "$(TEST_SET)" ] || [ "$(TEST_SET)" = all ]; then $(MAKE) --no-print-directory -s buildkernel buildworld pkgmirror TARGET=x86_64; fi
	@sh tests/run-all.sh

# TriLM 99M for trinix (nn/trilm): download the checkpoint (about 200 MB)
# and convert it into $(OUT)/trilm/trilm99m.tlm, with a venv of its own
# (numpy). The image gets the model on the next install if it has room;
# the trilm suite uses it.
TRILM_PY = $(OUT)/trilm/venv/bin/python
trilm: $(OUT)/trilm/trilm99m.tlm
$(OUT)/trilm/trilm99m.tlm: nn/trilm/convert.py nn/trilm/tlm.py
	@mkdir -p $(OUT)/trilm
	test -x $(TRILM_PY) || python3 -m venv $(OUT)/trilm/venv
	$(TRILM_PY) -c 'import numpy' 2>/dev/null || $(OUT)/trilm/venv/bin/pip install -q numpy
	$(TRILM_PY) nn/trilm/convert.py $(OUT)/trilm

clean:
	rm -rf $(OUT)

.PHONY: machine-vars help toolchain buildkernel buildworld image install installkernel installworld \
        fresh all run test test-quick archcheck clean fsck trilm
.SECONDARY:
