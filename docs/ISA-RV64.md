# ISA-RV64.md: trivm's RV64 machine

`trivm -m rv64 [options] program.elf` runs a binary machine next to the
ternary one: up to eight RV64IMAFD harts (RV64G: with Zicsr and Zifencei;
one host thread each) in M, S and U mode with Sv39 paging, a CLINT for
every hart, trivm's devices in an MMIO window
and host calls for bare programs. It is the machine the RV64 port of
trinix and the RV64 back end of the toolchain are built and tested on
(TOOLCHAIN-TARGETS-PLAN.md section 5.8): no QEMU and
no llvm. The instruction set itself is the RISC-V specification's
(unprivileged and privileged, ratified versions); this file is the
contract for what trivm implements of it and for the machine around it.

The code is emulator/src/rv64/; the suite is `rv64` (tests/rv64/).

## Running

| option | meaning |
|---|---|
| `-m rv64` | the RV64 machine (without it trivm is the ternary machine; `-m N` with a number stays the ternary RAM size) |
| `--ram N` | RAM in MiB, default 128 |
| `--host-calls` | ECALL from M mode is a host call (the default until an RV64 kernel exists) |
| `--no-host-calls` | ECALL from M mode traps as on hardware (cause 11); the console is put in raw mode, as for trivm's kernel |
| `-d F` | attach the disk image F |
| `-B a` | boot arguments (struct bootinfo `args`, register BOOTARGS) |
| `-t` | trace every instruction (mode, pc, instruction word) to stderr |
| `-v` | at the end print `[halt: code=C a0=V steps=N pc=P]` to stderr |
| `-c N` | N harts, 1 to 8 (default 1); each is a host thread |

The exit status of trivm is the program's: exit's a0 & 255, POWER's
value, 70 for an exception with no trap handler, 71 for a WFI that
nothing can end (as on trivm). Writing 254 to POWER reboots: the
program is loaded again into fresh RAM (exit(254) is just a status).

## Memory map

| address | size | what |
|---|---|---|
| 0x02000000 | 64 KiB | CLINT: hart h's `msip` at +4h (4 bytes), its `mtimecmp` at +0x4000 + 8h, `mtime` at +0xBFF8 (8 bytes each; 4-byte halves work too) |
| 0x10000000 | 4 KiB | trivm's device registers (below) |
| 0x80000000 | `--ram` | RAM; its last 4096-byte page holds the boot information |

Any other physical address raises an access fault (instruction, load or
store/AMO). PMP registers exist (pmpcfg0..15, pmpaddr0..63) but only
store what is written: there are no PMP checks.

## Start

- The program is a static ELF64 executable: `ELFCLASS64`, little
  endian, `ET_EXEC`, `EM_RISCV` (243). Each `PT_LOAD` segment is copied
  to its physical address (`p_paddr`) and filled with zeros up to
  `p_memsz`. Every segment must lie in RAM below the boot-information
  page; anything else is refused ("bad program").
- **So bare programs and the kernel are linked into RAM, at
  0x80000000 or above.** TOOLCHAIN-RV64.md section 3.8's text at
  0x10000 is for user programs under a kernel, whose page tables put
  them there.
- Every hart starts at `e_entry` in M mode, as out of reset on a board,
  with `a0` = its hart id and `a1` = the address of the boot
  information (a firmware parks all but hart 0; a bare program run with
  `-c N` sees all of them); every other register is
  0, `sp` too (the program sets it), and so are the f registers and
  fcsr. mstatus is 0 apart from UXL = SXL = 2 (64-bit), so FS is Off
  and the program turns floating point on; mtvec 0, satp 0 (bare),
  mtimecmp and stimecmp all ones.
- An exception that would enter M mode while mtvec points outside RAM
  stops the machine with a message (pc, cause, tval) and status 70.

### Boot information

`struct bootinfo` of `<sys/boot.h>` (the same structure trivm's BIOS
hands its kernel), laid out as an LP64 compiler lays it out: `long` is 8
bytes, `char` 1, natural alignment, 384 bytes in all. It sits at the
start of the last page of RAM, RAM base + size − 4096; `a1` points to
it. The kernel copies it before it hands out memory, as on trivm.

| field | value |
|---|---|
| magic, version, size | BI_MAGIC, 2, 384 |
| firmware | 0 (the emulator loaded the program; no BIOS) |
| memsz | RAM in bytes |
| nharts | the `-c` count |
| con_tty | 1 when stdin is a terminal |
| disk_blocks | sectors of the disk (4096 bytes each), 0 without one |
| nic | 0 |
| rtc | seconds since 1970 at start |
| timer, entropy | 1, 1 |
| slot | −1 (no kernel slots: the kernel came from the ELF file) |
| args | the `-B` string |
| the rest | 0 |

## The hart

- **RV64I, M, A, F, D, Zicsr, Zifencei** (RV64G). No C, V or H. F and D
  are below ("Floating point"). The A extension works across harts,
  which are host threads: an AMO is one atomic operation of the host
  on the word; LR reads the word and keeps a reservation (its address
  and the value read); SC succeeds only with a reservation for the
  same address and only if the word still holds that value (a host
  compare-and-swap: a value written back in between is not noticed,
  which locks and counters do not mind); SC, every trap and MRET/SRET
  clear the reservation. FENCE is a full host fence; FENCE.I does
  nothing (there is no decode cache, so code written to memory runs as
  it is). Memory is as ordered as the host makes it; the AMOs and
  FENCE order it.
- **Misaligned loads and stores** to RAM work (byte by byte when they
  cross a page; translation faults are raised before any byte is
  written). Misaligned LR, SC and AMOs raise address-misaligned (4 for
  LR, 6 for SC and AMOs); misaligned accesses to devices raise access
  faults.
- **Modes M, S, U.** misa reads RV64 with A, D, F, I, M, S, U.
- **Traps:** synchronous exceptions with the standard causes and tval
  (the faulting address; the instruction word for illegal
  instructions; the pc for EBREAK); delegation through medeleg (causes
  0-9, 12, 13, 15) and mideleg (SSI, STI, SEI); mtvec and stvec direct
  or vectored (interrupts to base + 4 × cause); xPP/xPIE/xIE, MPRV,
  SUM, MXR, TVM, TW (WFI in U mode is always illegal), TSR.
- **Interrupts** are checked every 1024 instructions and right after any
  instruction that may enable one (a CSR write, MRET, SRET, a CLINT
  write, WFI). Priority: MEI, MSI, MTI, SEI, SSI, STI.
- **Sv39** (satp mode 8; mode 0 is bare; other modes are ignored on
  write). The walk is the privileged specification's: 4 KiB, 2 MiB and
  1 GiB pages, misaligned superpages fault, PTE bits 63..54 must be 0
  (no Svpbmt, Svnapot). **A and D are set by the walk** (no page fault
  for them). A 256-entry TLB caches leaves; writing satp and SFENCE.VMA
  (any operands) flush it all. ASIDs are stored but not used.
- **WFI** waits until an interrupt is pending in mie (the global enables
  do not matter), sleeping on the host until the next armed timer or
  console input. When nothing enabled could ever end it, the machine
  stops with "[wfi: nothing can wake the machine]" and status 71.

### CSRs

| CSR | notes |
|---|---|
| cycle, time, instret (and mcycle, minstret) | cycle = instret = instructions; time = mtime; U and S access through mcounteren/scounteren bits 0-2; writes to mcycle/minstret are seen by the next instruction |
| hpmcounter3-31, mhpmcounter3-31, mhpmevent3-31, mcountinhibit | read 0, writes ignored |
| mvendorid, marchid, mimpid, mconfigptr | 0 |
| mhartid | the hart's id |
| fflags, frm, fcsr | illegal while mstatus.FS is Off; a write makes FS Dirty; frm keeps any 3-bit value (a reserved one traps only when an instruction uses it) |
| mstatus/sstatus, misa, medeleg, mideleg, mie/sie, mip/sip, mtvec/stvec, mscratch/sscratch, mepc/sepc, mcause/scause, mtval/stval, mcounteren/scounteren, satp | as specified |
| menvcfg | only STCE (bit 63) |
| senvcfg | reads 0 |
| stimecmp (Sstc) | STIP = (mtime ≥ stimecmp) while menvcfg.STCE = 1; S needs STCE and mcounteren.TM |
| pmpcfg0-15 (even), pmpaddr0-63 | storage only |
| tselect, tdata1-3 | read 0 (no triggers) |

mstatus and sstatus: FS (bits 14:13) is writable; SD (bit 63) is read
only, 1 while FS is Dirty; XS and VS are 0.

mip: MSIP from the hart's msip in the CLINT (any hart may write it: an
IPI; a WFI ends when it is set), MTIP from its mtimecmp, STIP from stimecmp
(with STCE; without it STIP is the bit M software writes), SEIP is the
bit M software writes OR the device interrupt (below); SSIP is
writable.

### Floating point

F and D as the unprivileged specification has them (version 2.2 of
the F and D chapters: FMIN/FMAX return the number when one operand is
a NaN and order −0 below +0). The code is fpu.c (decode, registers,
loads, stores, sign injection, min/max, compares, FCLASS, moves),
fphost.c (arithmetic) and fpround.c (rounding with integers).

- **Registers:** f0..f31, 64 bits each. A single in an f register is
  NaN-boxed: every instruction that writes a single sets the upper 32
  bits to ones; a single operand whose upper 32 bits are not all ones
  reads as the canonical NaN. FLW boxes; FSW and FMV.X.W take the low
  32 bits as they are (FMV.X.W sign-extends them); FMV.W.X boxes.
- **mstatus.FS:** while it is Off (0), every F and D instruction
  (loads and stores too) and every access to fflags, frm and fcsr is an
  illegal instruction. Writing an f register, a flag, or one of the
  three CSRs makes it Dirty (3); reading does not. SD shows Dirty in
  mstatus and sstatus. The machine starts with FS Off; trinix's kernel
  runs with it Off and turns it on for user processes (docs/OS.md
  "Floating point").
- **Rounding:** rm 0-4 are RNE, RTZ, RDN, RUP, RMM; 7 (DYN) takes frm.
  rm 5 or 6, or DYN with frm 5-7, is an illegal instruction, also for
  conversions that are always exact (FCVT.D.S, FCVT.D.W).
- **Flags** NV, DZ, OF, UF, NX accrue in fflags. Underflow is tininess
  after rounding with an inexact result, as RISC-V specifies.
  inf × 0 + c in the fused operations raises NV even when c is a quiet
  NaN. FMIN/FMAX and FEQ raise NV only for a signalling NaN; FLT and FLE
  for any NaN.
- **NaN results** are the canonical NaN, 0x7fc00000 or
  0x7ff8000000000000; no payload passes through (sign injection is not
  arithmetic and keeps its operand's bits).
- **Conversions to integers** round in the instruction's mode, then
  saturate as the specification's table says, with NV and no NX: below
  the range (or −inf) the smallest value, above it (or +inf, or NaN) the
  largest; for WU and LU a negative value that rounds to 0 is valid (NX
  only). W and WU results are sign-extended from 32 bits.
- **How it is computed:** FADD, FSUB, FMUL, FDIV, FSQRT and the fused
  operations run on the host's IEEE unit (`<fenv.h>`: fesetround,
  feclearexcept, fetestexcept; fmaf/fma) in RNE, RTZ, RDN and RUP, with
  the host's flags. fphost.c is built with `-ffp-contract=off
  -frounding-math` (and `#pragma STDC FENV_ACCESS ON` under clang); its
  operands and results are volatile; FLT_EVAL_METHOD must be 0 (no
  x87). The host's mode goes back to round-to-nearest after each
  operation. fpround.c rounds exactly with 128-bit integers (one
  rounding of the exact sum, product or quotient) where the host cannot
  give the RISC-V result: RMM, which no host mode offers; inexact
  results at or below the smallest normal, because some hosts (arm64)
  detect tininess before rounding; the conversions between S and D and
  to and from integers. FSQRT needs no such path: a square root is never
  exactly halfway between two values and never tiny.

## Host calls

With `--host-calls` (the default), ECALL in M mode does not trap: the
emulator performs a call chosen by `a7`, as Linux numbers them, puts the
result in `a0` and goes on at the next instruction. Buffers are physical
addresses and must lie in RAM.

| a7 | call | result in a0 |
|---|---|---|
| 93 | exit(a0) | stops the machine; the exit status is a0 & 255 |
| 64 | write(fd a0, buf a1, len a2) | the count written; fd 1 is stdout, 2 stderr; −9 (EBADF) for another fd, −14 (EFAULT) for a buffer outside RAM |
| 63 | read(fd a0, buf a1, len a2) | the count read, 0 at end of input; fd 0 only; −9, −14 as for write |
| other | | −38 (ENOSYS) |

ECALL from S and U mode always traps (causes 9 and 8), so a program can
run U-mode code and still end through a handler of its own in M mode,
as tests/rv64/env/riscv_test.h does.

## Devices

Register −k of the ternary machine's table (ISA.md "Device and control
registers") is at **0x10000000 + 8k**, one 8-byte register each. Loads
and stores must be aligned to their size; a narrower access reads or
writes the register's low bytes. Text is bytes on a binary machine, so
the console moves bytes (UTF-8), not code points. Implemented:

| k | address | name | access | meaning on RV64 |
|---|---|---|---|---|
| 1 | 0x10000008 | CON_OUT | w | write one byte |
| 2 | 0x10000010 | CON_STAT | r | +1 input ready, 0 none, −1 end of input |
| 3 | 0x10000018 | CON_IN | r | next byte, 0 none, −1 end of input |
| 4, 5 | 0x10000020, 28 | CON_ROWS, CON_COLS | r | terminal size (24 × 80 when unknown) |
| 6 | 0x10000030 | CON_TTY | r | 1 when stdin is a terminal |
| 7 | 0x10000038 | CON_MODE | w | 1 (at power-on): a newline byte reaches a terminal as CR LF; 0: as a bare line feed (as on trivm) |
| 10 | 0x10000050 | BLK_CMD | w | +1 read the sector into RAM, −1 write RAM to it, 0 flush (as on trivm) |
| 11 | 0x10000058 | BLK_SECT | rw | sector number |
| 12 | 0x10000060 | BLK_BUF | rw | physical address of 4096 bytes in RAM |
| 13 | 0x10000068 | BLK_STAT | r | 0 ok, −1 error (no disk, sector or buffer out of range) |
| 14 | 0x10000070 | BLK_SIZE | r | sectors on the disk (0: none) |
| 21 | 0x100000A8 | IPEND | r | lowest pending device IRQ (2: console input, 4: Ethernet receive, 5: host power button), 0 none |
| 22 | 0x100000B0 | IACK | w | clear device IRQ n; the console's (2) stays when the guest read CON_STAT or CON_IN since its last IACK and input or its end came after that read |
| 30 | 0x100000F0 | MEMSZ | r | RAM in bytes |
| 52, 53 | 0x100001A0, A8 | HARTID, NHARTS | r | the reading hart's id, the number of harts |
| 61 | 0x100001E8 | CLOCK | r | ms since power-on |
| 62 | 0x100001F0 | RTC | r | seconds since 1970-01-01 UTC |
| 63 | 0x100001F8 | INSTRET | r | instructions, in thousands |
| 65 | 0x10000208 | IDLEMS | r | ms spent in WFI |
| 66 | 0x10000210 | HOSTINFO | rw | as on trivm: write an index, read characters |
| 67 | 0x10000218 | BOOTARGS | rw | as on trivm |
| 68 | 0x10000220 | ENTROPY | r | 32 random bits from the host |
| 80, 81 | 0x10000280, 0x10000288 | NET_MACLO, NET_MACHI | r | low 32 and high 16 bits of the Ethernet MAC |
| 82, 83 | 0x10000290, 0x10000298 | NET_TXADDR, NET_TXLEN | rw, w | physical source address and frame length in bytes, write length to send |
| 84, 85 | 0x100002A0, 0x100002A8 | NET_RXADDR, NET_RXLEN | rw, r | physical receive buffer address and the last frame length in bytes |
| 86, 87 | 0x100002B0, 0x100002B8 | NET_RXCTL, NET_STAT | w, r | 1 arms one receive buffer, 0 disarms it; status 1 when attached |
| 90 | 0x100002D0 | POWER | w | new: stop the machine, the value is the exit status (254: reboot) |

Other registers in the window read 0 and ignore writes. The trivm CPU
registers of that table (IE, TVEC, EPC, PTBR, TMR, IPI, HART_START...)
are CSRs, the CLINT or not needed on RV64.

**The device interrupt.** New console input sets device IRQ 2 (edge
style, as on trivm) until IACK. Ethernet receive sets IRQ 4. A host power-off request sets IRQ 5 on
hart 0 until IACK. While
a device IRQ is pending, mip.SEIP
is set: a kernel in S mode takes it as a supervisor external interrupt
(cause 9) once mideleg delegates it, a program in M mode takes it
without delegation. A small interrupt controller (IPEND/IACK) instead of
a PLIC.

**The disk** is a plain byte image in 4096-byte sectors. The binary
TFS's block is one sector, 4096 bytes (decided 2026-11-27; docs/OS.md
"Disk layout"). Command 0 flushes the image onto the host's disk, and
the emulator flushes it at power-off, reboot and exit, as on trivm
(docs/ISA.md "Device and control registers": BLK_STAT −1 for no disk
or an emulator without the command, −2 for a failed flush; a flush with
nothing written since the last one asks nothing of the host;
`$TRIVM_FLUSH_LOG`).

**Ethernet.** `-n` attaches the NIC and `-N hostport:guestport` enables
it with a TCP forward bound to host loopback. Both machines use the
same gateway and the same frame queue (docs/NET.md). RV64's DMA
addresses are physical RAM addresses starting at 0x80000000. A
completed receive disarms the buffer and wakes WFI. Frames that would
run outside RAM are dropped.

## What trinix uses (TOOLCHAIN-TARGETS-PLAN.md Q15, decided by the port)

- **The boot path:** no BIOS. The kernel's ELF is the program; its
  first instructions in M mode delegate the traps and STI/SEI, set
  menvcfg.STCE and the counter enables, and MRET into S mode (MPP = S).
  The timer is Sstc's stimecmp, so no SBI call is needed. The kernel
  runs in S mode with Sv39 (docs/ARCH-PORT.md "The RV64 port").
- **trivm's own devices** (above), with the device interrupt as SEI and
  IPEND/IACK instead of a PLIC.
- **Harts:** `-c N`, one host thread each (above). The device
  interrupt goes to hart 0, as on trivm; IPEND reads 0 on the others.
  The firmware (os/boot/riscv64) parks the other harts and starts them
  for the kernel through SBI (docs/ARCH-PORT.md "SBI").

## Tests (suite `rv64`)

`python3 -I tests/rv64/core/run.py`, also in `make test`:

1. **Our programs** (tests/rv64/core/progs/*.s): the host calls (write,
   read, exit, the errors), the state at entry and the boot information,
   the device window and the disk, M-mode exceptions (cause, tval,
   epc), misaligned data, S and U mode with Sv39 (SUM, delegation,
   page faults, A/D bits, an illegal CSR access), the CLINT's software
   and timer interrupts through a vectored mtvec, the Sstc timer
   delegated to S, console input as an interrupt, ECALL from M mode
   trapping under `--no-host-calls`, a store across a page into an
   unmapped one (stval names the unmapped page); floating point where
   riscv-tests do not look (fp.s): FS Off trapping, Dirty and SD,
   NaN-boxing and the raw moves, RMM ties (normal and subnormal), the
   sign of an exact zero under RDN, underflow after rounding, inf × 0 +
   qNaN, conversions with RMM, reserved rounding modes.
2. **riscv-tests** (riscv-software-src/riscv-tests, BSD-3-Clause,
   copyright the Regents of the University of California) at a pinned
   revision, fetched into out/riscv-tests on the first run, never kept
   here; skipped with a message when the fetch fails. Every rv64ui,
   rv64um, rv64ua, rv64uf, rv64ud, rv64mi and rv64si test of the
   Makefrag lists runs as a -p- test, except three, named with their
   reason in run.py (two need the C extension, one PMP checks). They are
   preprocessed with `__riscv_flen` = 64, so rv64mi's csr test checks
   that an FSW traps while FS is Off. Today: rv64ui 54/54, rv64um
   13/13, rv64ua 19/19, rv64uf 11/11, rv64ud 12/12, rv64mi 15/15,
   rv64si 6/6.
3. **A negative control:** add.S with one expected value changed must
   fail, with that test's number.

**How riscv-tests are built without GNU tools** (TOOLCHAIN-TARGETS-PLAN.md
Q16): the host's C preprocessor (`cc -E -x assembler-with-cpp`) expands
them with our environment header (tests/rv64/env/riscv_test.h, in place
of the riscv-test-env submodule: the same p-environment steps, ending
with the exit host call instead of `tohost`), and **rvasm.py**, a small
RV64 assembler of the test harness (Python, with rvenc.py, rvfp.py
for F and D, and rvexpr.py), assembles the GNU-syntax subset they use straight into an
ELF64. It knows only that subset and stops at anything else, so a new
construct upstream fails the suite instead of passing silently. It was
chosen over a translator to tas syntax because tas has no RV64 yet;
once it has, the suite can also run the translated tests through tas
and tld. rvasm.py and the core's decoder are written by the same hands,
so a misreading of an encoding on both sides would pass; riscv-tests
check behaviour, not encodings. riscv-opcodes (Q17) would close that
gap and is not adopted yet.

## Speed

No decode cache: fetch, decode and execute every instruction, with a
fast path for the current fetch page and for untranslated RAM accesses.
On a sieve and a multiply/remainder loop written by hand in RV64
assembly (306M instructions, bare M mode), about 590 million
instructions a second on an Apple M-series host; trivm's ternary core
runs the same algorithm in C, compiled by trc (571M instructions), at
about 500 (2026-11-27; not the same instruction streams).
