# ARCH-PORT.md: a second machine for trinix

Part of the plan in docs/ARCH.md (section 4); the audit is
docs/ARCH-MAP.md. Steps A-E there come first; this is step F.

## The rule for every port: A/B kernel slots (2026-11-28)

A port brings a firmware for its machine, and the kernel boots from
kernel slot A or B of the disk's boot block (<sys/boot.h>), with the
checksum, the trial of a new kernel and the fallback to the other slot,
as on trivm (docs/OS.md "Boot"). The slot logic is
shared (os/boot); the machine's part is its console and disk access,
loading its kernel format and the hand-off. tfs kernel, kinstall and
`make installkernel` install into a slot on every machine.

## riscv64 on QEMU virt (reference), then x86_64

What riscv64 needs beyond steps A-E. Effort is given as new lines of
code and a rough size (S: about a day, M: a few days, L: a week or more,
for someone who knows the code).

| part | what | new lines | size |
|---|---|---|---|
| toolchain | clang `--target=riscv64-unknown-elf -mcmodel=medany -ffreestanding -nostdinc`, ld.lld, llvm-objcopy. A linker script; Makefile rules for `ARCH=riscv64`. No self-hosting (Q3). | 150 | S |
| boot | OpenSBI (QEMU's default `-bios`), kernel at 0x80200000 in S-mode, a0 = hartid, a1 = DTB. A tiny DTB reader (memory size, bootargs) or fixed virt addresses at first. | 200 | S |
| entry and traps | stvec; sscratch holds the frame (as SCRATCH1 does on trivm); save 31 registers + sepc + sstatus; ecall: a7 number, a0-a5 arguments, a0 result; restart = keep sepc, done = sepc + 4. mtrap.c's functions. | 350 | M |
| MMU | Sv39, three levels; the kernel in a direct map (P2V/V2P); U/R/W/X bits; sfence.vma; shootdown by IPI. pmap.c. | 350 | M |
| harts | SBI HSM `hart_start`, SBI IPIs, `__atomic` CAS, per-hart stacks. The BKL works as it is. (Done on trivm's RV64 core, through its own firmware: "SBI" below.) | 120 | S |
| timer, IRQs | SBI `set_timer` (CLINT behind it), PLIC for the UART and virtio. | 150 | S |
| console | NS16550 UART at 0x10000000 (polling output, IRQ input). | 80 | S |
| disk | virtio-blk over virtio-mmio, polled first, IRQ later; 4096-byte TFS blocks. | 300 | M |
| network | IPv4 and the emulator NIC's driver as loadable modules, on the shared gateway (see below) | | M |
| RTC, entropy | goldfish RTC (0x101000) for epoch; virtio-rng, or the Zkr seed CSR. | 120 | S |
| executables | ELF64 static loader (binfmt.c); crt0, syscall stubs, setjmp in asm. | 350 | M |
| modules | insmod links a module with tld -r at its address against /boot/kernel.map, as on trivm (done) | 0 / 400 | – / M |
| TFS | the binary geometry (8-byte words, 4096-byte blocks, 216-byte inodes, 32-byte dirents, own magic); tfs and fsck built for both (Q2; built: tfs mkfs8, tfs fsck and grow, /sbin/fsck). | 250 | M |
| libc float | binary printf/strtod digits and a libm (port, Q6). | 1500 (ported) | M |
| data model | steps B8, C5, D1 and, for text, D2. | (in A-E) | L for D2 |
| tests | qemu suite: boot, the os session, selfhost skipped; later inet, ssh. | 200 | M |

**Userland on riscv64.**

- **Works unchanged after steps C-D:** sh, the base programs (24
  portable as they are, 16 with the D1 fixes), the Tryton compiler,
  kilo, sbase, neatvi, deco, pdpmake, zlib/gzip, bzip2, dropbear, tls,
  crypto.
- **Works through `tern.h`, exactly but slowly:** tnn, trilm and Tryton's
  tnn module.
  - **Trivm-only:** tdb (until it learns ELF cores and riscv registers),
    insmod (until Q4), kinstall (OpenSBI loads the kernel), cc (it drives
    trc; on riscv there is no compiler inside), fptest, and the
    selfhost suite.

**x86_64** after riscv64, mostly new arch code. **Roughly twice
riscv64's arch effort:**

- **Boot:** multiboot via QEMU `-kernel` starts in 32-bit mode, so the
  port needs a long-mode trampoline and a GDT.
- **Kernel mechanics:** 4-level paging, IDT, TSS (a kernel stack per
  hart for interrupts).
- **System calls:** `syscall`/`sysret` with MSR setup, or `int 0x80`.
- **Interrupts and timers:** LAPIC and IOAPIC, the LAPIC timer
  calibrated by the PIT or HPET.
- **Starting harts:** INIT-SIPI with a real-mode trampoline.
- **Devices:**
  - **port I/O:** the console UART is on ports, so the device layer must
    allow port I/O as well as MMIO;
  - **virtio over PCI:** needs PCI enumeration;
  - **RTC:** the CMOS RTC.
- **Data model:** `char` is signed, so step B8's `u8` cleanup is
  required, not optional.

**What does not port:**

- **trivm's identity, as an emulator, ISA and toolchain.**
- **Self-hosting.** That stays a trivm property.
- **The TDOT speed of the NN work.** That is the point of trivm.

trinix on binary machines becomes the control group: the same OS, the
same programs and the same exact integer NN results, at the speed of
ordinary hardware.

## What the kernel still assumes (after step B)

What the generic kernel still assumes, or what arch/riscv64 has to
write, after step B (2026-11-27):

- **The arch files themselves:** entry code (trap entry and exit,
  `cas`, `wfi`, hart start through SBI HSM), mtrap.c for its frame
  (32 registers, sepc, sstatus; `CORE_NREGS` 32), pmap.c over Sv39
  with a real `pmap_next`, binfmt.c for ELF64, mdev.c, machine.h with
  functions where trivm has register macros, and early code that
  fills `struct bootinfo` from the device tree.
- **The kernel runs on physical addresses on trivm:** P2V and V2P are
  in place, but nothing maps the kernel, and the kernel's link address
  (`tld -b 2187`) and module loading (modalloc hands insmod the
  address the module runs at; insmod links TOB3 objects against
  kernel.map) are trivm's. A binary machine needs a kernel map and ELF
  relocations for modules, or no modules at first.
- **Text:** the tty's erase and pty.c's UTF-8 conversion treat a
  `char` as a code point; `tty_charlen` and `pty_bytes` (section 2)
  are not written. random.c writes one byte per tryte.
- **Sizes:** TFS on a binary machine would get `BSIZE` 5832 bytes from
  `BWORDS * WORD`, an odd size for a disk; the binary TFS (its own
  magic) has 4096-byte blocks, machine.h's `BWORDS` 512 (done: "The RV64
  port" below). Buffers sized in trytes (243, 2187,
  6561: dev.c, file.c, tty.c, procfs.c's tbuf, `PIPESZ`, `KLOG`,
  `ARGBUF`, `MAXFRAMES`) are plain sizes and work, but were chosen as
  powers of 3.
- **The socket ABI:** `struct sockaddr_in` is three words (inet4's
  `SIN_LEN`), trinix's own, not Linux's 16 bytes; libc changes with
  it (step C).
- **sock_send** reduces each tryte mod 256 for the byte view; on a
  byte machine that is a no-op loop that could go.

## What libc and the programs still assume (after step C)

After step C (2026-11-27; docs/ARCH-LOG-LIBC.md), for an RV64 user
space:

- **arch/riscv64 for libc:** system call stubs (`ecall`), crt0,
  setjmp/longjmp with its `jmp_buf`, `__sigtramp`; the data-model
  headers in os/include/arch/riscv64 (arch/null is only the clang
  check's) and a dispatcher line for them; C string functions exist
  already (string.c's twins).
- **Floating point:** an arch/riscv64 fpconv.c (IEEE digits and
  decimal-to-binary, our own, Q6) and a binary libm; math.h's
  `HUGE_VAL`, `INFINITY` and the libm prototypes become arch values.
- **Atomics:** pthread.c, stdio.c's lock and tlmpar.c call trivm's
  `__cas` directly; ARCH.md's `<arch/atomic.h>` is not written.
- **Varargs:** execl, execlp and execle walk their arguments from
  `&arg0` as an array; they need <stdarg.h>.
- **Sizes that are trivm's:** posix.c's `st_blksize` 2187 and sysconf's
  PAGESIZE 2187 and ARG_MAX; select's `fd_set` of one tryte per
  descriptor; stdio's BUFSIZ 2187 (a plain size, fine).
- **Bytes and text:** memcmp and strncmp compare plain `char` (wrong
  for bytes above 127 where `char` is signed; on trivm a `char` is a
  code point), scanf's character sets above 255, tbytes (the identity
  on a byte machine), ctype above 127: the text model, D2.
- **Model files:** done. A TLM1 file is a stream of 27-trit words;
  a binary machine's file holds each word as 8 bytes of BCT, the form
  nn/trilm/convert.py writes on the host (tfs stores those bytes as
  they are on the binary TFS, and turns them into 3 trytes a word on
  trivm's). One host file is the source of the numbers for both.
  tlm_rdw (os/lib/tlm.c, <tnn.h>'s TLM_WBYTES for the seeks) reads
  either form, fields packed 3 trytes a word (embeddings, token
  bytes, character classes) unpack through tlm_tryte, and the
  tokenizer works on code points decoded from the byte machine's
  UTF-8 strings, pieces encoded back. The byte machine's loader also
  unpacks the matrices and the head from the BCT bytes to one signed
  char a weight, so its dense sums are plain multiply-adds of the
  same exact integers (the packed t_dot kernels through tern.h stay
  the definition and the fallback; suites tern, rv64trilm, rv64tlz).
  install.sh puts the model into riscv64 images as into trivm's
  (TRINIX_NO_TRILM=1 still leaves it out).
- **crypt:** SHA-512 on emulated trits takes some 9 s for the default
  5000 rounds. On riscv64 crypt.c uses a plain 64-bit SHA-512
  (os/lib/arch/riscv64/sha512.h) under `#ifdef __riscv`; the key is
  the machine rather than `#ifndef __trivm__` because suite `tern`
  builds crypt.c on the host to test the trit path. The next binary
  machine adds its own define there.
- **Programs (step D1):** passwd.c and tnn.c miss a header, scantest.c
  has a code point in a char literal (the three allowlist entries);
  top and df take sizes from sysconf and statvfs; Tryton's generated C
  casts boxed values to `long` (ARCH.md D1). Then D2, the text model.
- **Trivm-only programs** stay so: tdb, insmod, kinstall, cc, fptest.
- **The toolchain:** an RV64 back end for trc, tas and tld (a separate
  piece of work, docs/TOOLCHAIN-TARGETS.md); tfconv.c stays in tools/trc.


## The RV64 port (as built)

The standard SBI path and the VisionFive 2 build use the same kernel,
with an Image header and FDT-selected devices. See [RISC-V boards](BOARDS.md)
for the loader contract and boot instructions. The description below
covers the emulator's RV64 machine and its firmware.

Trinix on trivm's RV64 core (`trivm -m rv64`, docs/ISA-RV64.md) has
up to eight harts, console, disk and an optional Ethernet interface. The
kernel is the same sources with os/kernel/arch/riscv64 (entry.tas,
machine.h, mtrap.c, pmap.c, binfmt.c, mdev.c), built by trc, tas and
tld `--target=riscv64` into out/riscv64 (`make buildkernel
TARGET=riscv64`: the Makefile's rules with the machine's
os/kernel/arch/riscv64/Makefile.inc). Suite `rv64os`
(tests/rv64/os/run.sh).

**The boot path.** As on a board, through a firmware that stays (the
next section, "SBI"):

- the emulator starts every hart in the firmware out/riscv64/bios.elf
  (at 0x84000000) in M mode with a0 = the hart, a1 = struct bootinfo
  (the last page of RAM); hart 0 boots, the others wait;
- the firmware loads the kernel from slot A or B (os/boot/boot.c) and,
  since the kernel's second word is KERNEL_SMODE (<sys/boot.h>),
  delegates the exceptions the kernel handles (medeleg: causes 0-8,
  12, 13, 15; not 9, ECALL from S) and the supervisor interrupts
  (mideleg: SSI, STI, SEI), sets menvcfg.STCE (the Sstc timer) and
  mcounteren, enables its own software interrupt (mie.MSIE), and
  MRETs into the kernel in S mode with a0 = 0, a1 = struct bootinfo,
  a2 = SBI_HANDOFF; bootinfo also says which RAM the firmware keeps
  (resv_base, resv_size: mem.c never hands it out) and that it
  answers SBI calls (sbi);
- entry.tas: hart 0's stack and id (tp = 0), scounteren, stvec, sie =
  SSIE + STIE + SEIE, then `rv_vm_init` turns on Sv39 with the kernel's
  own table, and `kmain` runs as on trivm;
- without the firmware (`trivm -m rv64 kernel.elf`, the banner test and
  suite rv64os) the kernel starts in M mode itself and does the
  firmware's part (mtvec stays 0: an exception in M mode stops the
  emulator with a message), with one hart; the others sleep in a WFI.
  A kernel without the KERNEL_SMODE mark (an older one in a slot) is
  started that way by the firmware too.
- kernel.elf is compressed (tools/kzip.c, docs/OS.md "Kernel slots A
  and B"): its entry is a decompressor at 0x83000000 that puts the
  kernel at 0x80000000 and jumps to it with the registers above as they
  came, so every path here is the same; kernel-full.elf is the kernel as
  linked, with symbols.

**SBI.** os/boot/riscv64/sbi.c answers the calls of the RISC-V SBI
specification (v2.0) that the kernel makes, as OpenSBI does on a
board, so that the kernel needs no change there:

| extension | functions |
|---|---|
| base (0x10) | spec version, implementation id and version, probe_extension, mvendorid/marchid/mimpid (0) |
| HSM (0x48534D) | hart_start(hartid, start_addr, opaque), hart_get_status |
| IPI (0x735049) | send_ipi(hart_mask, hart_mask_base) |

The firmware's M-mode trap vector runs on a stack per hart (mscratch).
An IPI is the target's msip in the CLINT: its machine software
interrupt comes to the firmware, which clears msip and makes the
supervisor software interrupt pending (mip.SSIP), the kernel's IPI. A
hart waiting for hart_start sleeps in WFI with mie.MSIE and MIE off;
hart_start writes the address and argument, marks the hart start
pending and sets its msip. Not done: hart_stop and hart_suspend, the
TIME extension (the kernel uses Sstc; a U74 board has no Sstc and
will need SBI set_timer), RFENCE (the kernel's shootdown uses IPIs),
PMP (the emulator does not check it).

**Harts.** The generic smp.c, as on trivm: one big kernel lock (CAS
is LR/SC), a shared run queue, idle in WFI, IPIs to wake an idle hart
and for TLB shootdown. smp_start allocates each hart's kernel stack
and calls hart_start(h, ap_entry, &rv_harts[h]); ap_entry takes its
stack and id from that struct, loads the kernel's page table and goes
to ap_main, then into the process it picked. In the kernel tp holds
the hart's id (arch_hartid); while a hart runs user code, the x0 slot
of its trap frame holds its struct's address (x0 is never saved), so
trap_entry finds its stack and id before it touches other kernel
data. Each hart has its own timer (stimecmp), its own floating-point
owner (a hart that takes a frame's f registers clears every other
hart's claim on it), and only hart 0 takes the device interrupt.
Suites rv64smp and rv64threads.

**Addresses.** RAM is mapped at its own address in every table by one
1 GiB page (root[2], kernel only), and the device window by one 2 MiB
page at 0x10000000 (kernel only), so the kernel's pointers are real
addresses before and after paging. The kernel's "physical" addresses
count from RAM's start (`P2V(pa) = pa + 0x80000000`), so frame 0 is
RAM's first page, as mem.c expects. User space is [0x10000,
0x10000000): a program's text at 0x10000, the stack below
0x10000000. pmap.c allocates the level-0 tables on demand; pmap_enter
panics when there is no frame for one (it cannot fail on trivm, and
its signature stays). A table being freed is never the one in satp
(pmap_destroy switches to the kernel's first; it compares satp
values: satp is negative as a long, mode 8 in its top bits). The
kernel stack is 16 pages, as on trivm.

**Traps and interrupts** keep trivm's model: sstatus.SIE stays 0 in S
mode, so the kernel is never interrupted; user mode runs with them on;
idle is WFI, which wakes on a pending interrupt, then `handle_irqs`
polls. `arch_irq_pending` reports IRQ_TIMER when `time` has passed the
next tick (stimecmp; mtime counts at 10 MHz), then IRQ_IPI when sip
has SSIP, and otherwise (hart 0) IPEND; acknowledging the timer moves
stimecmp on, acknowledging an IPI clears SSIP. The trap frame is x0..x31,
sepc, sstatus, fcsr and f0..f31 (docs/OS.md "Floating point": saved
when FS is Dirty, loaded unless the hart holds them); sscratch holds
it while in user mode. ECALL: the number
in a7, arguments a0..a3, the result in a0, trinix's numbers; entry.tas
moves sepc past the ECALL, so a blocking call steps back 4 bytes. A trap
from S mode (a kernel bug) prints scause, sepc and stval and stops with
status 98.

**libc and programs** (`make buildworld TARGET=riscv64`: the whole
world from trivm's lists, nothing left out; MACHINE=riscv64 os/mkdisk.sh and os/install.sh
make its image): os/lib/arch/riscv64 has
crt0.tas (argc, argv, envp from sp; sp aligned to 16 before main),
sys.tas (the stubs, generated from trivm's list: `LI a7, N; ECALL`, the
arguments already in a0..a3; setjmp/longjmp over sp, s0, ra, s1..s11;
`__sigtramp`; `__cas` by LR/SC), rt.c (no trc runtime: only the
64-bit printf and strtoll digits that rt64.c does on trivm), and the
floating point (since 2026-11-28): fpconv.c (printf's and strtod's
digits through tools/trc/bfconv.c, the code trc folds constants with;
%a and the 0x input form; signbit, fpclassify), fpu.tas (sqrt, sqrtf,
fma) and libm in C (math.c, mathexp.c, mathtrig.c, mathint.h; the
constants from mathgen.py). Makefile.inc's LIBC_SKIP names trivm's
own parts (rt64, fp, tfconv), LIBC_MORE riscv64's (bfconv, mathexp,
mathtrig). Programs are linked at 0x10000 (`tld -b 65536`).

**The binary TFS** (docs/OS.md "Disk layout"): 4096-byte blocks (one
constant), one sector of the RV64 disk; `tfs mkfs8`, tools/tfs8.c.
tfs fsck and grow work on it, and /sbin/fsck is built for riscv64 from
tools/fsck.c: the checker (tools/tfsck.h) and the file system code
(tools/tfscore.h) are trivm's, compiled with the binary layout (`TFS8`:
512 words or 4096 bytes a block, a word 8 little-endian bytes, 18
inodes a block, 32-byte entries). Nothing in them is per machine but
that layout block, the word codec and the raw block I/O.
`MACHINE=riscv64 os/mkdisk.sh` IMG makes an image with the riscv64 world in it and the
kernel and its map in /boot (for reference: there is no boot loader,
the emulator loads out/riscv64/kernel.elf from the host).

**Booting to sh:** `trivm -m rv64 --no-host-calls -d IMG
out/riscv64/kernel.elf` (`-B single` for single-user). init mounts / read
and write, finds no /etc/rc and no /sbin/login and starts sh on the
console. Suite `rv64os` runs a session there: files, redirections,
pipes, cd/pwd, loops and arithmetic (a 64-bit product), a `#!`
script, ps, /proc/cpuinfo, a missing command, and shutdown (a signal
to init), booted with `-B vmcheck` (freed frames are poisoned and
checked).

**fsck at boot**, as on trivm (docs/OS.md "Boot"): the image has
/sbin/fsck and /dev/disk; the kernel mounts / read-only and reports the
superblock's clean flag, init runs `fsck -p` when it is not set and
reboots after a repair. The kernel and init needed no change for it.
Suite `rv64os` kills the emulator after a write (a power loss) and
checks that the next boot runs fsck and comes up clean; then it damages
a copy of the disk in every way tests/fsck/corrupt8.py knows, and the
report /sbin/fsck -p prints at boot must equal the one `tfs fsck -y`
prints on the host for the same image; init reboots, and the second
boot is clean.

**Where the word size showed** (the kernel wrote a word where libc
has an `int`; on trivm both are one word): pipe's descriptors, wait's
status and a thread's tid are written as `int` now; poll copied back
`m * 9` units (3 * WORD on trivm); readdir read 27-unit entries with
the name at 3; tcgetpgrp read the word TIOCGPGRP writes into an `int`.
Each change compiles to the same code on trivm. Still a word where an
`int` may be passed: FIONBIO's argument (no program here uses it).

**Compiler bugs:** none showed. trc, tas and tld for riscv64 built the
kernel, libc, sh and the sbase programs, and they ran as built; the
failures on the way were the ABI points above and libc's floating
point. With floating point, one more LP64 point: printf read `%x` and
`%u` arguments as a `long`, and an `unsigned int` arrives
sign-extended (the psABI's representation); it now takes their 32 bits
(and prints `l` ones unsigned).

**Floating point** (2026-11-28): suite rv64os runs df -h, seq, printf,
sort -n, fptest, scantest and fpswitch (two processes in one long
floating-point loop while the timer switches between them, a third
signalling the parent, whose handler computes too; every result equal
to the loop run alone). With the kernel's restore of the f registers
turned off, fpswitch fails.

**Networking.** The emulator shares the Ethernet register engine and
slirp gateway with trivm. On RV64 the adapter copies frames to and
from physical byte addresses and wakes WFI via the supervisor device
interrupt. IPv4 and the tnic driver are loadable modules, as on trivm
(os/modules/inet4.c, os/modules/arch/riscv64/tnic.c; insmod links a
module at its address with tld -r, docs/OS.md "Modules"). The RV64 libc uses native 64-bit SHA-512 compression for
password login. See docs/NET.md and the `rv64inet` and `rv64ssh` suites.

**Threads** (2026-11-29, with the harts): pthread.h's stack region
is 256 KiB with a 4096-byte guard (trivm's 3^11 trytes left stacks
misaligned, so thread_create refused them); libc's int lock and futex
words go through `__casi` (LR.W/SC.W; a `long` CAS on them was
misaligned or hit the next field); the kernel's futex word is an int,
and thread_create checks a pc for instruction alignment (INSN_ALIGN,
4 here), not word alignment.

**What remains for packages on RV64:**

- the remaining trivm-isms of ARCH-PORT.md's two lists above (sizes in
  trytes, `st_blksize`, select's fd_set).

**TriLM** ("Model files" above): TriLM 99M loads and runs in trinix
on riscv64 with the same tokens and logits as on trivm and under
CPython, and tlz is a package for both machines. Suites rv64trilm
and rv64tlz. The speeds are in nn/README.md: the control group at
ordinary hardware's pace, some 15-22 times slower per token than
trivm's TDOT in the same emulator on the same host.
