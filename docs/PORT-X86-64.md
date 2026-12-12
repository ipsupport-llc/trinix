# PORT-X86-64.md: trinix on x86-64, native for Proxmox/KVM

**Status: steps 1-5c done (branch muse/x86): the toolchain
builds the system, it boots to a shell in QEMU (suite x86boot),
networks through virtio-net (suite x86inet), runs on 4 CPUs
(suite x86smp), boots by itself from an MBR disk (suites
x86disk on virtio-blk and x86scsi on virtio-scsi) and gives a
login on the VGA text screen with the PS/2 keyboard (suite
x86vga) - a Proxmox VM with its defaults, no settings changed
(docs/PROXMOX.md). The release builds its qcow2. This file is the plan
and the record of the decisions; it changes in the same commit as
the code it describes.** The map is how riscv64 went (docs/ARCH.md, docs/ARCH-PORT.md,
docs/TOOLCHAIN-TARGETS.md, docs/TOOLCHAIN-RV64.md): our own retargeted
trc/tas/tld, the arch/ layer, the same kernel and userland, UTF-8 text
on a byte machine. The goal: a Proxmox (KVM) VM boots trinix with no
host OS under it.

## 1. The machine for testing

- QEMU x86_64, machines `q35` and `pc` (SeaBIOS is Proxmox's and
  QEMU's default firmware), serial console on COM1 (0x3f8) and the
  VGA text screen with the PS/2 keyboard, a disk on virtio-blk-pci
  or virtio-scsi-pci (binary TFS, as riscv64), virtio-net-pci. KVM
  when present, TCG else. The suites run the devices modern-only
  (disable-legacy=on) on q35 and legacy (disable-modern) on pc.
- This host is arm64 with no QEMU installed; Colima/Docker runs
  linux/amd64, which the toolchain suite uses to run the static ELFs.
  `brew install qemu` gives qemu-system-x86_64 for the boot tests.

### Boot path (decided)

Two stages, so testing starts before a firmware loader exists:

1. **Now: Multiboot (v1) + QEMU `-kernel`.** QEMU loads the v1
   header, not Multiboot2. The kernel ELF carries a v1 header in its
   first 8 KiB (address fields: text physical 1 MiB, kernel linked at
   RAM_BASE + 1 MiB; tld's -p writes the same into the ELF); a
   32-bit stub (.bits32) builds boot page tables, enters long mode
   and jumps to the 64-bit kernel. GRUB and Proxmox's kernel boot
   take the same header.
2. **For the Proxmox disk image: our own MBR loader (done).** The
   disk is partitioned (mkboot.py): sector 0 our MBR
   (os/boot/x86_64/mbr.tas) with one bootable partition of type
   0x9F at sector 2048 holding the TFS image unchanged (its boot
   block, slots A/B, file system); the reserved sectors 1..128
   before the partition hold the second stage (stage2.tas +
   loader.c). The MBR can only use the BIOS to read the disk, so
   it loads the second stage through int 13h extensions; the
   second stage then reads the slots over its own disk driver
   (virtio-blk, or target 0 LUN 0 on a virtio-scsi controller;
   the modern interface first, legacy as the fallback - not the
   BIOS disk services, so the disk the kernel will use is the
   disk that booted). Its messages go to COM1 and the VGA text
   screen alike. The second stage is this
   machine's BIOS in the sense of os/boot/boot.c: the same slot
   rules (trial tries, checksum, fallback, the boot block written
   back), no boot menu (a VM's console may be nobody's terminal;
   the boot arguments are empty). It collects the E820 map in
   real mode, synthesizes the Multiboot information for the same
   kernel entry as stage 1, and leaves the slot it booted in a
   struct bootinfo at 0x7300, which the kernel takes its bootslot
   from - so kinstall and the good-start confirmation work as on
   the other machines. The kernel's disk driver finds the TFS
   through the partition table (disk.c) and sees the partition
   as the disk; a bare TFS image (the -kernel suites) has no MBR
   and is read from block 0 as before. SeaBIOS loads the MBR; no
   UEFI. UEFI can come later behind the same 64-bit entry.
   Suite x86disk boots such a disk with only the disk attached
   (-machine q35, no -kernel), kinstalls into slot B and boots
   the trial to its confirmation.

Memory map and the command line come from the Multiboot
information, parsed into struct bootinfo in mtrap.c, as the
firmware leaves it on the other machines.

## 2. The toolchain

`--target=x86_64` in trc, tas and tld; `make ... TARGET=x86_64` like
riscv64. Directory names follow the target: `tools/trc/x86_64/`,
`tools/tas/x86_64.c` + `x86_64d.c`, `tools/tld/x86_64.c`,
`os/kernel/arch/x86_64/`, `os/lib/arch/x86_64/`,
`os/include/arch/x86_64/`, `os/boot/x86_64/`, tests under
`tests/x86/`. Suite names: `x86cc` first.

### Data model (as riscv64, one change)

LP64, little-endian, natural alignment, IEEE binary32/64 through
bfconv.c, `long double` is `double`, UTF-8 strings. The change:
**`char` is signed** (the System V AMD64 psABI), so `char` and
`signed char` are one type object and plain `char` differs from
`unsigned char`. Constant folding, literal typing and struct layout
are riscv64's rules.

Predefines: `__x86_64__ __x86_64 __LP64__ _LP64 __SIZEOF_*__
__BYTE_ORDER__` (little). `__trinix__` and `__TRC__` as everywhere.

### Calling convention

System V AMD64 for integer and pointer arguments: RDI, RSI, RDX, RCX,
R8, R9, then the stack; RAX (and RDX for a second eightbyte) returns;
RBX, RBP, R12-R15 callee-saved; 16-byte stack alignment at a call; no
red zone (the kernel uses the same code).

**Stage-1 deviation, the same shape as riscv64's lp64:** a `float` or
`double` travels as its bit pattern in the integer registers above,
and only the arithmetic goes through SSE (XMM0/XMM1, never live
across anything). Structs are classified as all-INTEGER eightbytes:
up to 16 bytes in one or two registers, larger by a hidden copy
pointer. So integer calls match the psABI exactly (hand-written
assembly, syscalls, the entry code), while floating-point and large
struct arguments match only between code trc compiled - which is all
of trinix. A variadic callee stores the six argument registers below
its stack arguments, so `va_list` is a plain pointer
(os/include/arch/x86_64/stdarg.h); AL is not read. Moving floats to
XMM argument registers later changes only the back end and stdarg.h.

One more frame fact: the register save area must touch the stack
arguments for the plain-pointer `va_list`, so it overwrites the
return address's own slot; the prologue first copies the return
address (and the caller's RBP) below the save area, and a function
returns by jumping to the copy, not with RET. Hand-written assembly
that keeps the stack balanced may use RET as usual: a compiled
caller's CALL put the same address in the same place.

Representation in a register is riscv64's: `int`/`unsigned int`
sign-extended from 32 bits (a 32-bit operation is followed by
MOVSLQ), sub-word types extended by their signedness, a `float` its
32 bits zero-extended. Conversions, spills (a slot per nesting
depth, RBP fixed after the prologue), register homes (RBX, R12-R15)
and the frame shape mirror tools/trc/rv64/ with RAX the
accumulator, RCX the second operand (also the shift count), RDX,
R8-R10 scratch, RBP = the address of the first stack argument.

**The SSA middle end (tools/trc/ir/; the default, `TRC_OLDBE=1`
keeps the text back end above).** The middle end built for riscv64
(docs/TOOLCHAIN-RV64.md) compiles x86-64 with the same passes:
lowering, SSA, copy propagation, folding, GVN, LICM, load
forwarding, DCE, Chaitin-Briggs allocation with coalescing. What
is machine in it sits behind a per-target table (ir/mach.c);
emission is ir/emit_x86.c: two-address forms (MOVQ then OP,
MOVSLQ after 32-bit forms), division through RAX:RDX and a
variable shift through CL (the allocator is told those are
written), CMPQ + Jcc/SETcc, base+disp32 addressing (tas has no
index form), R10/R11 kept as scratch, the frame above unchanged
(RBX, R12-R15 callee-saved; no frameless leaf, the return uses
the copied address), floats through XMM0/XMM1 as before. The text
back end also has its peephole table now (x86_64/peep.c).

Measured (static instruction counts in the .tas): tests/cc, old
back end 21028, with the new peephole 19746, the IR 14872; the
SQLite amalgamation (ports/sqlite/sqlite3t.c) 345033 against
253704; the kernel 84365 against 68226, its ELF 428232 bytes
against 350408. Timed in the x86cc container (300 runs each,
coarse seconds): pow2 2s against 1s, cval 5s against 3s, sqlitec
2s against 1s. Correctness: x86cc whole, a differential run of
the same programs through both back ends, and x86boot, x86inet,
x86smp, x86disk, x86scsi, x86vga on a world built through the IR.

### tas: syntax and objects

tas keeps its own syntax: upper-case Intel mnemonics, `OP dst, src`,
memory as `off(base)`, `;` comments, the same directives as riscv64
(.byte .half .word .dword .zero .asciz .align; .align in .text pads
with NOP). Width is a suffix where it matters: ADDQ/ADDL, MOVQ/MOVL,
the extending loads MOVSBQ/MOVZBQ/MOVSWQ/MOVZWQ/MOVSLQ. A store is
`MOVQ off(base), reg`. Pseudo-instructions: LI (MOVABS when needed),
LA (LEA rip-relative), NOP, RET. All branches, jumps and calls use
the rel32 forms, so every instruction's size is fixed by its
operands' shapes and pass 1 never relaxes.

The instruction set is what trc emits plus what the hand-written
assembly needs: the integer ALU (with ADC/SBB), shifts and rotates
(ROL/ROR/RCL/RCR, by an imm8 or by cl; a count of 1 takes the D1
form), BSWAP/BSWAPQ, CMOVcc (a Q or L suffix, as CMOVAEQ or CMOVLL;
none means 64-bit), IMUL (the one-operand rdx:rax form too), MUL's
128-bit product, IDIV/DIV, CMP/TEST, SETcc, MOVSLQ, CQO, PUSH/POP,
CALL/JMP (register forms too), the SSE scalar float operations and
conversions named in tools/trc/x86_64/float.c, SYSCALL; the kernel
adds port I/O, CLI/STI/HLT, IRETQ, control-register moves, LGDT/LIDT
and friends as its code lands. For the crypto assembly tas also has
the packed SSE2 forms (MOVDQA/MOVDQU, PXOR and the packed adds,
shifts, shuffles and unpacks they need) and, behind the libc CPUID
probe only, the extension instructions AESENC/AESENCLAST/AESDEC/
AESDECLAST/AESIMC/AESKEYGENASSIST, PCLMULQDQ, SHA256RNDS2/
SHA256MSG1/SHA256MSG2 and SSSE3's PSHUFB/PALIGNR. Suite x86enc
(tests/x86/enc) assembles each of these with tas and with the host's
clang and compares the bytes. Encodings are built by arithmetic
only (the trc subset), so a trc-built tas writes the same bytes as
the host's.

Objects are TOB8 (tools/tas/rv64d.c's byte format) with target
number **2**; libraries TLIB8 likewise. Relocation kinds
(tools/tas/x86enc.h, shared with tld): ABS64 (1), ABS32 (2), PC32 (3,
the S + A - P - 4 of a rel32 or rip-relative field).

### tld: the executable

A static ELF64 (ET_EXEC, EM_X86_64 = 62), text RX and data+bss RW,
section headers and a symbol table unless -s, or the raw image with
-r - riscv64's writer with its three relocations. Default layout is
tld's (text at -b, data at the next page); user programs link at
0x10000 as on riscv64.

## 3. The kernel (built, in that order)

os/kernel/arch/x86_64/: entry.tas (Multiboot header, the .bits32
stub - tas gained it, with CR and segment operands, LGDT/LIDT/LTR,
INVLPG, RDMSR/WRMSR, CPUID, RDTSC, RDRAND, STMXCSR/LDMXCSR, MOVUPS,
INT, JMPF and LOCK CMPXCHG - long-mode entry, IDT stubs and trap
entry/exit saving the xmm state on every entry), machine.h, pmap.c
(4-level paging, 4 KiB pages, RAM at RAM_BASE + pa in every space
on 2 MiB supervisor pages, user space the low 2 GiB), mtrap.c (the
GDT, IDT and TSS, the PIC remapped with only the PIT and UART
unmasked (the keyboard's IRQ1 joins them, only to wake a CPU),
the PIT as timer and counter-read clock, syscall by
INT 0x80 - number in rax, arguments in rdi, rsi, rdx, r10 - the
frames, the Multiboot parse), mdev.c (the COM1 UART, the CMOS
clock, RDRAND entropy with a counter fallback), virtio.c (virtio
over PCI: the modern 1.x interface through the PCI capabilities
- common, notify, ISR, device config in memory BARs,
VIRTIO_F_VERSION_1, split queues addressed in the common
config - with the legacy I/O-bar interface as the fallback for
transitional devices; every PCI bus is scanned, as q35 puts
devices behind root ports), disk.c and disk_scsi.c (the root
disk: a virtio-blk device if there is one, else target 0, LUN 0
on a virtio-scsi controller with READ(10)/WRITE(10)/READ
CAPACITY(10); one queue, polling), vgacon.c and ps2kbd.c (the
screen's terminals on the VGA text screen, 80x25 at 0xB8000
with the CRTC cursor, and the i8042 keyboard in its translating
mode sending the riscv64 USB keyboard's xterm sequences;
attached in kmain beside the serial console, with a login on
each from /etc/defaults/ttys as on riscv64),
binfmt.c (the same ELF with EM_X86_64). Interrupts on in user
mode, off in the kernel, the kernel polls them as elsewhere.

SMP: CPUs are numbered by APIC id and counted in the ACPI MADT
(mtrap.c's x_acpi_cpus; ids must be exactly 0..n-1, else the boot
CPU runs alone). pmap.c maps the top physical gigabyte (the LAPIC)
at 4 GiB in every space. Application processors start by
INIT-SIPI-SIPI through a 16-bit trampoline copied to physical
0x8000 (entry.tas's x_ap_tramp, hand-encoded bytes as tas has no
16-bit mode), which enters long mode over the boot page tables;
x_start_ap leaves it the stack and CR3 in a mailbox and waits for
it to answer before it wants the kernel lock. Per-CPU state is a
TSS (rsp0 follows the running thread), a trap frame pointer and
trap vector/error words, all indexed by the APIC id trap entry
reads before it touches anything shared. A CPU's timer is its
LAPIC timer (vector 48, calibrated against the PIT, which stays
the clock behind a lock of its own); the IPI is vector 49, and TLB
shootdown is the generic one (smp.c through arch_ipi). The PIC's
lines still reach only the boot CPU. Suite x86smp boots QEMU with
-smp 4 and checks what tests/smp checks on the other machines:
nproc says 4 and every CPU runs user code.
Per-thread kernel stacks (the kernel's move to arch_switch and
ksleep): a context is rsp as after the call returns, the resume
address, rbx, rbp and r12-r15 (machine.h KCTX_WORDS, entry.tas
arch_switch; a new thread resumes in a trampoline that CALLs its
entry, since compiled code reads its return address off the stack);
the scheduler points the TSS's rsp0 at the running thread's stack
(x_kstack_set), so trap entry stays on the stack it landed on.
MAXFRAMES caps the frame table at 16 GiB of RAM as on riscv64.
IRQ_OTHER exists; kernel.irq.* has nothing to route on the PIC (it
answers ENODEV, and /proc/interrupts has no device rows), and
kernel.panic does not reboot by itself (the VM's host restarts it).
libc follows the byte machines: <endian.h> and htons swap on
little-endian x86-64, <inttypes.h> takes the LP64 formats, and the
stubs for _stat, _getrealtime, _setrealtime, _tkill (105),
_thread_cancel (106) and _cancel_ctl (107) are in sys.tas, whose
sysret now calls __sysfail like riscv64's.

Then init and sh from the shared userland: os/lib/arch/x86_64/
(crt0.tas, sys.tas with the INT 128 stubs and setjmp over rbx and
r12-r15, fpu.tas with sqrt and a double-rounded fma - tas has no
VEX yet - and riscv64's rt.c, fpconv.c and libm, same LP64 model),
os/mkdisk.sh MACHINE=x86_64 (mkfs8 already fit; tfs's kernel check
learned EM_X86_64), and the boot suite tests/x86/boot (x86boot):
a fresh image boots to a shell, driven over QEMU's telnet serial
port. make buildkernel buildworld TARGET=x86_64.

The clock: mdev.c's x_epoch reads the CMOS RTC (registers 0, 2, 4,
7, 8, 9; BCD or binary, 12 or 24 hours) at boot, and x_set_epoch
writes it whenever the time is set and at shutdown.
`kernel.rtc_offset` handles an RTC kept in local time (rc.conf's
rtc_offset). The suite tests/x86/clock (x86clock) reboots one QEMU
with a local-time RTC four times: the offset, a time set with date
lasting a reboot, and the RTC written back in local time.

Networking: os/modules/arch/x86_64/tnic.c is a virtio-net PCI
driver over virtio.c's transport (one receive and one transmit
queue, no offload features; the received header is 12 bytes on
the modern interface) under the machine-independent inet4 module; the kernel
routes its PIC line to IRQ_NET (mtrap.c's x_irq_route, IDT vectors
32-47; entry.tas answers master and slave EOIs and notes the vector
that woke x_wfi, since the polling model asks after the trap).
rc.net is unchanged: it finds inet4.o and tnic.o and configures
10.0.2.15. Suite x86inet (tests/x86/inet) checks eth0, ping on
loopback and to the gateway, TCP over loopback and HTTP from the
host through QEMU's user networking.

Left: ACPI (the power button, a q35 power-off; docs/PROXMOX.md
"Stopping"), SYSCALL in place of INT 0x80, UEFI, and the rest of
the rv64 os-suite programme for this machine (posix jobs threads
self...) under tests/x86/.

## 4. Steps and their state

| step | state |
|---|---|
| 1. this plan, the machine and boot decisions | done |
| 2. trc/tas/tld `--target=x86_64`, tests/x86/cc (suite x86cc) | done: 27 built, ran in Docker linux/amd64 and matched the host |
| 3. kernel arch/x86_64 to a serial console and TFS root | done |
| 4. libc arch part, buildworld, disk image booting to sh in QEMU | done: suite x86boot runs a shell session |
| 5a. virtio-net and the IPv4 module (suite x86inet) | done |
| 5b. SMP | done: suite x86smp (4 CPUs, every CPU runs user code) |
| 5c. MBR loader, modern virtio, qcow2 for Proxmox | done: the MBR loader (suite x86disk), modern virtio for blk, net, scsi and the loader with legacy fallback (suites x86boot both ways, x86inet, x86scsi), the VGA console and PS/2 keyboard (suite x86vga), the release qcow2 and docs/PROXMOX.md |

Each step leaves the tree building (`make toolchain buildkernel
buildworld` for trivm and riscv64) and its suites passing; only the
suites a step touches run before its commit.

## Proxmox guest agent

In the VM's Options, enable QEMU Guest Agent with the VirtIO channel.
Stop and start the VM so QEMU adds the controller. In trinix as root run

    sysrc qemu_ga_enable=YES
    service qemu_ga start

The default is off. The panel can now show IPv4 addresses and request
a clean shutdown through init. The agent uses the named serial port
`/dev/vport/org.qemu.guest_agent.0`. See qemu-ga(8) for its commands.
Freeze requests flush writes but cannot suspend them. Quiesce applications
separately when a backup requires it.

## Proxmox memory

Leave Ballooning Device enabled in the VM's memory settings. The
built-in balloon(4) driver supplies guest statistics and follows the
host target without a service. Set minimum memory below the VM's
configured memory to allow the host to shrink it.

Free page reporting is a separate feature of the same device. Check
the boot message for `reporting 1`. With QEMU, use
`-device virtio-balloon-pci,free-page-reporting=on,deflate-on-oom=on`
to offer both reporting and deflation under pressure. A host may
offer statistics alone. Reporting can reduce QEMU's resident memory
even while the configured size stays constant.
