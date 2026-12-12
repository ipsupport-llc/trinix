# ARCH-MAP.md: machine dependencies of trinix, file by file

This is the audit behind docs/ARCH.md, which has the plan. It lists what
in this tree would break or mean nothing on an ordinary binary machine
(LP64, 8-bit `char`, clang or gcc), and why.

**Snapshot.** Audited at commit 2ebac74. Line numbers come from that
commit. Function names are given as well, because the threads work
(shared address spaces, futex, TLB shootdown, pthreads) is rewriting
mem.c, proc.c, smp.c, trap.c, exec.c, sysproc.c, stdlib.c and stdio.c
and will shift their lines. When this was audited nothing of that work
had been committed.

**Since the audit (2026-11-27).** Line numbers below stay those of
2ebac74. What landed since and matters here:

- **Kernel size:** 7038 lines with kernel.h, net.h and entry.tas (was
  5964). After steps B1-B7 the generic kernel (os/kernel/*.c, *.h) is
  6654 lines and os/kernel/arch/trivm 500: entry.tas 129, machine.h
  161, mtrap.c 92, pmap.c 61, binfmt.c 57 (arch/null/machine.h, 90,
  is for the clang check only).
- **`MMIO()` uses:** 52 lines in 11 kernel files: smp.c 14, procfs.c 8,
  proc.c 7, trap.c 6, bio.c 4, main.c 4, random.c 3, tty.c 3, exec.c 1,
  mem.c 1, signal.c 1. tnic.c adds 9. Since step B3 none is left in
  the generic kernel: they are machine.h's `arch_*` accessors, and
  tnic.c has its own `NIC()`.
- **Trap-frame indices `tf[...]`:** 30 lines in 6 files: signal.c 8,
  trap.c 7, thread.c 7, exec.c 3, core.c 3, proc.c 2. Since step B2
  they use machine.h's `TF_*` names; none is a number. Since step B4
  only mtrap.c and machine.h's system call macros touch the frame.
- **thread.c (183 lines, new):**
  - a new thread's frame is written by index (`tf[1]`, `tf[24..28]`,
    `ESTAT_USER`);
  - futex takes its fourth argument from `tf[4]`.
  - Class (a). It belongs in mtrap.c's `arch_*_frame` (step B4; done:
    `arch_thread_frame`, and `arch_sysarg(tf, 4)` for futex).
- **smp.c:** `tlb_shootdown(struct tgroup *)` and the IPI handler write
  `R_PTBR` to flush. These move behind `pmap_shootdown` and
  `pmap_activate` (B5, B6). Done differently: they call machine.h's
  `arch_pt_load` and `arch_tlb_flush` (B3); the protocol stays generic.
- **Page-table work outside mem.c** (15 lines at the audit): none since
  step B5. exec.c, core.c, trap.c, procfs.c and mem.c's uvm_* go
  through pmap_* (arch/trivm/pmap.c), which alone knows the PTE
  encoding.
- **The BIOS** is C now: os/boot/bios.c (471 lines) and start.tas (29).
  It has kernel slots A and B and fills `struct bootinfo` (generic,
  `<sys/boot.h>`) at `BOOTINFO_PA` in page 0. os/kernel/bootinfo.c
  (138 lines) reads that structure and is generic apart from the
  address. Since step B3 mem.c and smp.c take memory and harts from it
  (bootinfo.c probes MEMSZ and NHARTS only without one; the address is
  machine.h's `arch_bootinfo()`).
- **Literal word sizes:** since step B2 the kernel writes `WORD`
  (machine.h) wherever a 3 meant `sizeof(long)`. The 3s left are not
  word sizes: pollfd's three fields (dev.c), the trit decoding of
  ESTAT (trap.c, step B4), the logo's arithmetic mod 3.
- **The build plumbing** of "The in-system build" below is gone (ARCH.md
  step A):
  - install.sh and gensrcmk.sh no longer list files;
  - tfconv.c is built from /usr/src/tools/trc.
- **libc (steps C1-C5, 2026-11-27):** the machine's part is in
  os/lib/arch/trivm (sys.tas, crt0.tas, fpu.tas, string_s.tas,
  tlm_s.tas, rt.c, rt64.c, fp.c, math.c, fpconv.c) and
  os/include/arch/trivm (limits, stdint, stddef, stdarg, float,
  setjmp, tern). tnn.c, tlm.c, crypt.c and tryton.h use <tern.h>, so
  they build anywhere; printf and strtod reach the float format only
  through os/lib/fpconv.h; malloc counts in `sizeof(long)`. The rows
  of the libc table below describe 2ebac74.

**Classes**, as used everywhere below:

- **(a) mechanics:** boot, traps, MMU, context switch, CAS, MMIO
  devices, harts and IPIs, the system call ABI, signal frames, core
  dumps, the executable and module formats.
- **(b) data model:** char is a tryte (−9841..9841, a whole code point),
  a word is 27 trits and 3 trytes (`sizeof(long) == 3`), sizes are in
  trytes, EOF (−1) is also a valid char, bytes are carried one per
  tryte, and the disk layout is in words and trytes.
- **(c) ternary on purpose:** TDOT and the other `__t*` builtins, trit
  tricks, balanced-ternary arithmetic, ternary floating point.
- **(d) toolchain:** what only trc, tas or tld can build, and the
  in-system build.

**How it was checked.** The audit used grep and reading. Every C file of
os/ and tools/ was also parsed with clang (`-fsyntax-only -nostdinc
-ffreestanding -I os/include`, host target; net.c and mem.c also with
`--target=riscv64-unknown-elf`). That
checks the syntax only: it proves nothing about what the code does on a
binary machine. The ports were diffed against their upstream sources.

## Totals

| part | files | lines | (a) | (b) | (c) | clang syntax errors |
|---|---|---|---|---|---|---|
| kernel os/kernel (C + kernel.h, net.h, entry.tas) | 23 | 5964 | 15 files | 12 files | 0 | 2 (fs.c `bmap` used before its declaration; procfs.c needs the generated version.h) |
| modules os/modules | 5 | 1283 | tnic.c | inet4 via net.c helpers | 0 | 0 |
| boot os/boot | 1 | 107 | all | | | n/a (tas) |
| libc C os/lib/*.c | 34 | 8856 | signal.c (sigtramp) | 14 files | 4 files | 7 files, 34 errors (27 of them undeclared `__t*` builtins) |
| libc asm os/lib/*.tas | 5 | 773 | all | | tlm_s.tas | n/a |
| headers os/include | 64 | 1989 | setjmp.h | limits, stdint, stddef, stdarg, float, sys/types, select, statvfs | tryton.h, tnn.h | stdint.h uses trc's `__uint8`, `__uint16` |
| programs os/bin, os/sbin, os/tests (+ tryton.h) | 69 | 10999 | tdb, insmod, kinstall, crash | 16 files | tnn, trilm, fptest | 5 files, 5 errors |
| Tryton runtime os/lib/ty*.c + tryton.h | 10 | 2795 | | str = code points | 6 builtins (host fallback exists) | 0 |
| ports | 672 | 148 505 | | 6 ports | gzip, bzip2, crypto | not run (diffed against upstream instead) |
| toolchain tools/ | 21 | 9072 | tas, tld, wio.h | wio.h, tfscore.h | | 0 (already built by the host cc) |
| emulator | 15 | 3401 | it is the machine | | | builds with the host cc |

Results:

- **Overlaps.** libc's 8856 lines include the Tryton runtime's .c files,
  and tryton.h is counted in both the Tryton row and the programs row.
- **Clang accepts almost everything.** The kernel has 2 errors and libc
  has 34, most of them the `__t*` builtins. The tree is long-centric:
  `-Wshorten-64-to-32` reports 1 warning in the kernel and 15 in all of
  userland. **The problems are in meaning, not syntax:** literal word
  sizes (`* 3`), bytes kept in plain `char`, one code point per `char`,
  and the ternary floating-point format.
- **The ternary builtins:** 294 calls in all. 180 are in ports/crypto,
  84 in os/lib and os/include, and the rest in ports/gzip, ports/bzip2,
  tests/cc and tools/trc. Every one in ports/ already has the upstream
  code beside it (`#else`). In os/lib only the Tryton runtime has a
  fallback (tyrt.c:480).

## Kernel (os/kernel)

The design is unusual, and it helps a port.

- **Per-hart kernel stack.** No process has a kernel stack of its own,
  and there is no `swtch()`. A trap saves the user registers into
  `cur->tf` (entry.tas:21-61).
- **Run to completion.** The kernel runs to the end of the trap. Leaving
  restores whichever frame `curtf` points to (trap_return,
  entry.tas:64-96).
- **Blocking restarts.** A blocking call re-executes TRAP: `tf[27] -= 3`
  in sleep_on (proc.c:57).
- **The machine-specific core is small:** the frame layout, entry and
  exit, the syscall restart, and the PTBR write that switches address
  spaces.

| file | lines | class | what (line: detail) |
|---|---|---|---|
| entry.tas | 129 | a | `_start`: stack, TVEC=-40 (7-16). trap_entry: 27 registers into the frame at SCRATCH1=-46, EPC=-41, ESTAT=-44, then the stack by HARTID (21-61). trap_return: restore and RFE (64-96). `wfi` (98). `cas` (102-106). `ap_entry` (109-119). `halt_machine` (121). Hart 0 kstack of 34992 trytes = 16 pages (126). `kstack_tops` 8 words (129). |
| kernel.h | 528 | a, b | **(a)** MMIO register map (9-43); EXC_* and IRQ_* (45-57); PAGE 2187, NPAGES 3^9, PTFRAMES 27, USTACK_TOP 3^16, UTEXT, ESTAT_USER (59-65); `long tf[29]` in struct proc (235); BKL_HELD reads HARTID (319); cas, ap_entry, trap_return, wfi, halt_machine (325-342); pt_* (362-367). **(b)** BSIZE 2187, BWORDS 729, NINDIRECT 729, DIRENT 27, DIRSIZ 24, IPB 27 (113-125); `buf.data` as `long[BWORDS]` (156); dinode = 27 words (162-167); PIPESZ 2187 (75); TTY buffers 2187 (466-468); magics are powers of 3. **(d)** `__and` (436) is a trc bit helper. |
| main.c | 220 | a, b | **(a)** kputc writes CON_OUT (6). clock_ms/epoch read CLOCK/RTC (153-154). panic → `halt_machine(99)` (114). The timer is started by a TMR write (217). kmain ends in trap_return (219). **(b)** kmemcpy/kmemset copy words when `addr % 3 == 0` (128-144). kprintf's `%d` reads a `long` (84), which on LP64 breaks every caller that passes an `int`. **(c, cosmetic)** the boot logo, Pascal's triangle mod 3 (172-197). |
| mem.c | 252 | a, b | Threads work: yes. **(a)** frame count from MEMSZ (mem_init, 17). The kernel uses physical addresses directly, `(char *)(f * PAGE)` (frame_alloc 52, frames_alloc 74, uvm_copy 163). The page table is one flat table of PTE words, `pt + page * 3` (pt_get/pt_set 101-102). A negative PTE is read-only (uvm_unmap 131, uvm_copy 156, va2pa 190). A pool of 27-frame tables (85-99). MAXFRAMES 3^10 (9). **(b)** `fref[]` is a `char` reference count (12): fine up to 9841, but it overflows at 127 with an 8-bit char. fetchword checks `va % 3` (239). **(d)** `__rt_alloc` (248) is a trc runtime hook. The rest (uvm_* logic, copyin, copyout, stack growth) is generic. |
| proc.c | 284 | a | Threads work: yes. sleep_on restarts with `tf[27] - 3` (57). timer_tick reads INSTRET and IDLEMS and writes MON_* hints (94, 109-110). handle_irqs: IPEND/IACK and the IRQ numbers (124-135). switch_to writes PTLEN/PTBR, which also flushes the TLB (143-144). do_fork copies the frame and sets `tf[1] = 0` (181-182). user_init calls `halt_machine` (279). Scheduler, sleep and wakeup, wait and exit are generic. |
| trap.c | 243 | a | Threads work: yes. trap() reads ECAUSE and EVAL (42), decodes the balanced trit in ESTAT (46-50), and flushes PTBR after a stack fault (fault, 30). sys_sbrk writes PTBR (74). Arguments are `tf[1..3]`, and the **number is the TRAP operand** delivered in EVAL (syscall 99-102). msleep and pause skip the TRAP with `tf[27] + 3` (171, 189). Power-off calls `halt_machine` (220). The switch (107-241) is generic. |
| smp.c | 203 | a | Threads work: yes. BKL on `cas` (bkl_lock/unlock 27-40). HARTID (32, 44, 117, 196). IPI (kick_idle 134). SCRATCH1 = frame (smp_exit 144). wfi (smp_idle 157). NHARTS (smp_init 166). HART_PC and HART_START (smp_start 186-188). TMR (ap_main 201). The BKL protocol and the unlocked windows are generic. |
| signal.c | 136 | a | The signal frame is a raw copy of the 29-word `tf` plus the signal number pushed on the user stack, with `lr = sigtramp` (deliver_signals 82-94). sys_sigreturn restores only the ESTAT flag trit (117-130). PTBR write (94). |
| exec.c | 208 | a, b | Threads work: yes. The TRX header is 8 words, magic 3^14 (load 122-125). Text is made read-only by negating PTEs (147-148). The initial stack is argc, argv, envp in words of 3 (150-170). Registers sp, pc, status (179-181). PTBR (206). ARGBUF 19683 (9). The `#!` handling, argument collection, close-on-exec and cmdline are generic. |
| core.c | 135 | a | The core layout holds the frame `tf[0..28]` (74-77). The header is in words of 3 (82). Format comment (7-17). Magic 3^14+1. |
| bio.c | 71 | a, b | Disk I/O by DMA, synchronous, a 729-word sector per command (disk 27-36). getword/putword are a word view of a tryte buffer (24-25). |
| fs.c | 545 | b | TFS geometry: inode at `* 81` (dino 127); the bitmap is one `char` per block (balloc 59-65, bfree 116-117); superblock word 8 is the clean flag (18, 38). The code is plain C. A binary port changes the on-disk format, so the sizes must come from `sizeof`. clang error: `bmap` used before its declaration (255). |
| sysfile.c | 548 | b | A directory entry is the inum word followed by the name at `de + 3` (249-258). stat is `long st[9]` (272-281). `copyin(.., 3)` (509). `__and` (70). The rest is generic. |
| dev.c | 170 | b | poll copies `n * 9`: a pollfd is 3 words (sys_poll 153-164). The raw disk is addressed by BSIZE (66-100). |
| tty.c | 419 | a, b | **(a)** console input from CON_IN, where c < 0 means end of input (console_fill 196-200); window size from CON_ROWS/COLS (374-375). **(b)** a `char` is one code point, so erase, kill and werase remove one char = one character (164-174). On a byte machine they need UTF-8 awareness (like IUTF8). winsize is copied as 3 trytes (397-405). |
| pty.c | 192 | b | The master side converts code points to UTF-8 and back (encode/decode 62-100, read 112-128, write 140-161). On a byte machine this is the identity. TIOCGPTN copies 3 trytes (188). |
| random.c | 126 | a | ENTROPY and INSTRET (68-69, 86). The ChaCha20 core uses `u32 = unsigned int` (19), which is right on LP64. The output is "one byte per tryte". |
| procfs.c | 555 | a, b | HOSTINFO (host_cpu 130-141). MEMSZ, INSTRET, BLK_SIZE (224, 245, 271, 304). BOOTARGS (procfs_init 536-538). cpuinfo describes trivm (223-251). meminfo counts in trytes (`BWORDS * 3`, 209; " T" units 125). dirent_put places the name at `+ 3` (418-424). vino packs 729 entries per pid (63-65). |
| module.c | 124 | a | Modules are TOB3 objects that insmod links in user space with tld against kernel.map. The kernel copies the image into physical frames (header 1-10). Loading and unloading are otherwise generic. |
| net.c, net.h | 616 | b | Bytes are kept in plain `char`: get16, get32, net_csum (453-468) assume `char` is 0..255. The send path folds trytes to 0..255 (257-259). With a signed 8-bit `char` (x86_64) every byte ≥ 128 goes wrong; with riscv64's unsigned `char` it works. |
| sysproc.c, file.c | 260 | — | Portable. |

Kernel summary:

- **Machine-specific:** roughly 700-900 lines.
  - Wholly: entry.tas plus the parts of trap.c, smp.c, mem.c, signal.c,
    exec.c, core.c, bio.c, main.c and procfs.c listed above.
  - The (a) uses: 46 lines with `MMIO()` in 11 files, 39 lines touching
    the trap frame in 6 files, 15 lines of PTE work outside mem.c.
- **Data model:** about 40 literal word sizes (`* 3`, `% 3`, `24`, `9`
  as byte counts) in exec.c, signal.c, mem.c, dev.c, tty.c, pty.c,
  sysfile.c, procfs.c, core.c, main.c and proc.c; the TFS geometry
  constants; bytes in plain `char` in net.c.
- **The other ~4900 lines are generic C** that clang already parses.

## Modules (os/modules)

| file | lines | class | what |
|---|---|---|---|
| tnic.h, arch/trivm/tnic.c | — | a | The driver for the emulator's NIC: registers 80..87, IRQ 4, DMA buffers, shared by both machines. tnic.h is the driver; trivm wraps it as a loadable module (registers at −80..−87), riscv64 links it into the kernel (os/kernel/arch/riscv64/tnic.c, MMIO 0x10000000 + 8k). |
| inet4.c, inet4/tcp.h, inet4/udp.h | 1199 | b | IPv4, TCP and UDP. They go through net.c's get16/put16 and the `char` byte convention. Their constants (M32 2^32) are fine on LP64. |
| hello.c | 15 | — | Portable. |

Module format: the machine's object (TOB3, TOB8) linked by `tld -r -b
BASE -K /boot/kernel.map` (os/sbin/insmod.c): a TRX image on trivm, the
raw bytes from BASE on riscv64 (its first, measuring link is made at
RAM_BASE, as calls into the kernel reach 2 GiB). The NIC driver for
riscv64 is os/modules/arch/riscv64/tnic.c.

## Boot

`os/boot/bios.tas` (107 lines, class a) is trivm's firmware. It loads
the kernel from the boot block (sector 0, magic 3^14), and runs from
`tfs kernel` and `kinstall` (reserved blocks, `KRESERVE 243` in
tools/tfscore.h). A binary machine would use OpenSBI plus QEMU
`-kernel`, or a multiboot loader on x86_64.

## libc (os/lib, os/include)

| file | lines | class | what |
|---|---|---|---|
| sys.tas | 374 | a | 70 system call stubs: arguments from `0(sp)`, `3(sp)`, `6(sp)` into r1..r3, then `TRAP n`; sysret sets errno. `__sigtramp` (170, TRAP 36). setjmp/longjmp keep sp, fp, lr and 14 callee-saved registers, 17 words (246-280). |
| crt0.tas | 17 | a | argc, argv, envp from the stack; calls main, then exit. |
| fpu.tas | 10 | a, c | sqrt and sqrtf are the DSQRT and FSQRT instructions. |
| string_s.tas | 96 | a | strlen, strcmp, memcpy and memset by hand. string.c has no C versions of these four. |
| tlm_s.tas | 276 | a, c | tlm_mv5 and tlm_head45: TDOT matrix-vector kernels. They have no C version. |
| rt.c | 170 | d | trc's helpers for the C bit operators (41-bit window). It is also linked into the kernel (Makefile `KERN_OBJ`) and used by tests/cc. trivm-only. |
| rt64.c | 268 | d | trc's 64-bit integers as two 32-bit limbs. trivm-only. |
| fp.c | 54 | d | trc's conversions between double and int64. trivm-only. |
| tools/trc/tfconv.c (compiled into libc) | 635 | c, d | Exact decimal↔ternary float conversion; printf and strtod use it. Ternary-FP only. |
| math.c | 387 | c | libm for ternary doubles, working on the exponent field (P18, P27, 12-60). A binary machine needs a binary libm. |
| stdio.c | 620 | b, c | Threads work: yes. "One byte is one tryte" (1-2). No trit conversion exists (`t` is only the C99 length modifier, 417). fread and fwrite stop on EOF only when the flags say so, because −1 is a valid tryte (243, 263). fmt_float takes the two words of a ternary double to `__tf_digits` (309-345). |
| stdlib.c | 364 | b, c | Threads work: yes. malloc counts in words of 3 trytes and checks alignment with `% 3` (63-164); it grows by at least 2187 words (91). strtod goes through `__tf_from_dec` (280-335). |
| crypt.c | 344 | c | SHA-512-crypt computed on trits: 29 lines with builtins, the trit form of libtomcrypt. Needs a plain SHA-512 (the upstream one). |
| tnn.c | 155 | c | `__tdot` (107). Weights are packed 27 to a word. A C fallback is easy (exact integers). |
| tlm.c | 345 | c | `__tshl`, `__text`, `__tdot` (32, 156-170, 192) plus tlm_s.tas. Fixed point in powers of 3. A fallback is possible; the "same integers as the host" test still holds. |
| tlmtok.c | 256 | b | Code points up to 9841 (13, 242). Weight rows in 729-word blocks (65). |
| tbytes.c | 133 | b | The byte view, `#pragma trc byte_char` (2). On a byte machine it is the identity (`#ifndef __trivm__`). |
| posix.c | 788 | b | st_blksize 2187 and st_blocks (55-56). sysconf PAGESIZE 2187 and ARG_MAX 19683 (205-206). NAME_MAX 255 (491). |
| socket.c | 357 | b | The resolver assembles bytes from plain `char` (222-239). `htons` and friends are the identity, and addresses are `long` (include/netinet/in.h:7, 27). |
| scanf.c | 255 | b | A `char` is a whole tryte (28). `[set]` handles characters above 255 separately (53-69). |
| unix2.c | 265 | b | select's fd_set holds one tryte per fd (include/sys/select.h:3). |
| ctype.c | 17 | b | Code points ≥ 128 count as alpha. |
| signal.c | 32 | a | Passes `__sigtramp` to the kernel (11-21). The convention is trinix's own. |
| Tryton runtime: tyrt, tylist, tylib, tylm, tyexc, tybytes, tynet, tyio, tyhttp + tryton.h | 2795 | b, c | A str is `char *`, one code point per char (tryton.h:8; `chr()` up to 9841, tyrt.c:255-261; tybytes.c:246). The builtins map to `__t*` on trivm only (tryton.h:278); the host version is tyrt.c:480-510. No test builds this runtime on the host today. |
| string.c, glob.c, libgen.c, pwd.c, regex.c, termcap.c, time.c, unix.c | 1545 | — | Portable. |

Headers, class (b) unless noted:

- **limits.h:** CHAR_BIT 9, CHAR_MAX 9841, INT_MAX = LONG_MAX = 3^27/2,
  UINT_MAX = ULONG_MAX = 2^32−1.
- **stdint.h:** `int32_t` is `int` (a 27-trit word). `uint8_t` and
  `uint16_t` are trc's `__uint8` and `__uint16`. `intptr_t` is `long`.
  SIZE_MAX is 3^27/2.
- **stddef.h:** `size_t` is signed `long`.
- **stdarg.h:** argument slots of 3 trytes on the stack.
- **float.h:** FLT_RADIX 3, 21- and 45-trit mantissas.
- **setjmp.h (a):** 17 words.
- **sys/types.h:** every id and size is `long`.
- **stdio.h:** BUFSIZ 2187.
- **sys/statvfs.h, poll.h:** pollfd is 3 longs.
- **tbytes.h, tnn.h, trinix.h:** trinix's own. modalloc takes trytes.

On a binary machine these headers come from the compiler (stdarg,
stddef, stdint, limits, float) or get a second arch variant (setjmp).
Two changes there alter the semantics of existing code: `size_t`
becoming unsigned, and `ULONG_MAX` becoming 2^64−1. Programs that test
`size_t < 0` or rely on `unsigned long` wrapping at 2^32 must be found
first. In os/, `unsigned long` appears in df.c and stdlib.c (strtoul)
and in the headers that declare them; neither depends on the wrap.
random.c's ChaCha20 uses `unsigned int`, 32 bits on both machines.

## Programs (os/bin, os/sbin, os/tests): 10999 lines with tryton.h

| verdict | lines | files |
|---|---|---|
| portable as is | 1135 | 24 standalone programs and tests (init, login, su, sysctl, ifconfig, sigtest, ...) |
| small fixes | 1544 | 16 files |
| sh | 2580 | small fixes |
| ty + tryton.h | 5112 | small fixes |
| trivm-only | 628 | tdb, insmod, kinstall, cc, fptest |

About 130 lines would change in all. Details:

- **Network ABI.** These programs read `*(long *)h->h_addr` and keep
  ports in host order, because trinix's htons is the identity: ping.c:50,
  wget.c:50, nc.c:76, and the original httpd client. Moving to standard headers means
  htons and memcpy there.
- **qsort comparators.** trinix declares `int (*)(void *, void *)`
  (stdlib.h:36). top.c:207 and sh/edit.c:371 pass `const void *`. This
  is a clang error today.
- **Code points in `char`.**
  - scantest.c:60: `"\x43f"`, a clang error.
  - ttyinfo.c:76, 78, 141.
  - os/bin/httpd/static.c checks for trytes outside the byte range.
  - sh edit.c, the line editor (395-400, 530-536): insert, erase and
    cursor moves are per char.
  - sh expand.c:147: `${#v}` is strlen.
  - ty lex.c:94-105 stores `\x`/`\u` escapes up to 9841 as one char;
    ty ops.c:139-165 emits `\xNNN`.
- **Plain `char` compared with −1:** biotest.c:14, 22; devtest.c:17
  (char signedness differs between riscv64 and x86_64).
- **Page and units.**
  - top.c:223, 239: `pages * 2187`.
  - df.c:14-16, 42: tryte units.
  - crypttest.c and trilm.c read INSTRET from /proc/cpuinfo.
- **Generated Tryton C (an LP64 bug, reproduced):** boxed() (ops.c:99-104)
  casts only pointers to `long`. For `x = [a < 2, True]` the host-built
  ty emits `ty_lit(2, (((g_a < 2L))), (1))`: two `int`s that
  `ty_lit(long n, ...)` (tryton.h:131) reads as `long`. Fix: cast every
  element.
- **trivm-only on purpose:**
  - tdb.c (275): core and TRX formats, 27 registers, `% 3`.
  - insmod.c (113): tld, TRX.
  - kinstall.c (46): boot block.
  - cc.c (126): drives trc → tas → tld.
  - fptest.c (68): ternary FP expectations such as `third * 3 == 1`.
  - tests/crash.c:13: `*(int *)-1` is a device address. On riscv64,
    divide by zero does not trap either.
- **Data files:**
  - /etc/rc.net loads tnic.
  - motd, os/www/index.html and os/share/doc/welcome describe trits.

## Ports (ports/, per directory): 148 505 lines

Each text port was diffed against its upstream release after
`unifdef -U__trivm__`: kilo 323d93b, sbase c546c3a, neatvi dd42d81,
deco 0792ba3, pdpmake 02f03e2, zlib 1.3.1, bzip2 1.0.8. Their import
commits already held local edits, so `git diff` from the import would
miss some. crypto and dropbear were imported unmodified (8260a22,
9ce9190, dropbear 2026.94) and were diffed from those commits. Results:

| port | lines | changed vs upstream | `__trivm__` blocks | builtins | verdict for a binary build |
|---|---|---|---|---|---|
| kilo | 1308 | 0 | 0 | 0 | unchanged |
| sbase | 24656 | 4 files, ~90 lines | 8 | 0 | upstream after unifdef; unguard the real fixes (rev.c:28 inverted UTF-8 test, tar.c pipe reads) |
| neatvi | 10024 | 8 files, ~103 lines | 15 | 0 | #ifdefs right; cursor keys (vi.c:294) under an OS macro |
| deco | 11549 | 14 files, ~187 lines | 9 | 0 | #ifdefs right; upstream K&R needs `-std=gnu89` |
| pdpmake | 4470 | make.c +135 | 2 | 0 | fine; the `-j` jobserver (make.c:289) is plain POSIX, unguard it |
| gzip (zlib + gzip.c) | 21320 | ~845 lines in 8 zlib files | 19 | 14 | zlib fine; gzip.c (601, our own): its byte view is plain read/write off trivm |
| bzip2 | 9380 | ~1680 lines in 9 files | 68 | 11 | upstream I/O in the `#else`; pragmas byte_char + int32 (bzlib.h:25) |
| crypto (libtomcrypt, libtommath, curve25519) | 29749 | +1533/−3 in 33 files, ~1800 new lines | 67 | 180 | real work: the guard also means "standalone without dropbear" (the ChaCha20 PRNG, rng_get_bytes and SHA-1 are enabled only there, tomcrypt_dropbear.h:84-94), needs splitting |
| dropbear | 34082 | 0 (Makefile.trinix, localoptions.h) | 0 | 0 | upstream configure |
| tls (our own) | 1967 | — | 2 | 0 | small: tls.h:18 unguarded `#pragma trc byte_char`; needs the crypto split |

Two findings matter for the plan:

1. **`__trivm__` covers more than the machine.** Some blocks are fixes
   or features that a binary build also wants: sbase rev and tar,
   pdpmake `-j`, neatvi cursor keys and no AF_UNIX, tls `uptime()`. They
   need a second macro (`__trinix__`, meaning the OS) or no guard at
   all.
2. **The ternary speed paths (c) are all reversible.** Undefining
   `__trivm__` leaves no builtin behind in any port.

The Makefile.trinix and install.trinix conventions, and the
`#include "main.c"` wrappers of deco and pdpmake, are trinix build glue.
A binary build would use the same Makefile.trinix rules with another
compiler, or upstream's build.

## Toolchain (tools/) and emulator

| file | lines | class | note |
|---|---|---|---|
| tools/trc/* | 6401 | d | The C compiler for trivm. Host C, also built by trc itself (selfhost). Only targets trivm. |
| tools/tas/tas.c | 745 | a, d | The trivm assembler. Module name = basename of the input (731-735), so local symbols are `basename$name`. |
| tools/tld/tld.c, tldar.h | 693 | a, d | Linker, archives, `-r`/`-K` for modules, `-M` maps (`mod$name`, 488). |
| tools/wio.h | 160 | b | Word I/O: on the host a word is a u64 of BCT, on trivm 3 trytes (`#ifdef __trivm__`, 33). Shared by tas, tld, tfs and fsck. |
| tools/tfscore.h, tfs.c, fsck.c | 1073 | b | TFS: 729-word blocks, 27-word inodes, DIRENT 27, KRESERVE 243. Shared by the host tool and /sbin/fsck in trinix. |
| emulator/ | 3401 | a | The machine itself. Host C, pthreads. |

## Sources shared across the future top-level trees

These decide whether a later `git subtree split` is clean.

| source | used by | consequence |
|---|---|---|
| tools/trc/tfconv.c | trc (constant folding), libc (printf, strtod: Makefile rule `$(OSO)/lib/tfconv.tas`; install.sh:75 copies it to /usr/src/lib), tests/cc | trinix (trivm arch) depends on toolchain source |
| os/lib/rt.c | libc, the kernel (`KERN_OBJ`, gensrcmk.sh `kernel/rt.o`), tests/cc | trc runtime used by kernel and tests |
| os/lib/rt64.c, fp.c | libc, tests/cc | same |
| tools/wio.h, tfscore.h | tas, tld, tfs (host), fsck (trinix) | the file system code lives in tools/ but belongs to trinix |
| os/include | trc's default `-I`, tests/cc, the Tryton host build | |
| os/bin/ty | built with the host cc (tests/ty/run.sh:31) and inside trinix | already portable C |

Dependencies are acyclic:

- toolchain needs nothing but a host C compiler. The emulator needs
  nothing.
- trinix-on-trivm needs toolchain, both as build tools and as sources:
  tfconv.c, and wio.h for fsck.
- The trinix tests need the emulator.

## The in-system build

How the in-system build works today:

- os/gensrcmk.sh writes /usr/src/Makefile from the host Makefile's
  lists: `LIBC_C`, `KERN_C`, `SBINS`.
- install.sh fills /usr/src **flattened**:
  - os/kernel/* → /usr/src/kernel
  - os/lib/* and tfconv.c → /usr/src/lib
  - tools → /usr/src/tools
  - the directory list is hard-coded at install.sh:15-17 and 69-71.
- tests/self/run.sh requires the inside build to match the host
  build byte for byte: tas, tld, trc, fsck, libc.a and the kernel.

What constrains a reorganisation:

- **Link order.** The kernel object order comes from `KERN_C`. Any move
  must keep it the same in both builds, or SAME-kernel fails.
- **Object basenames.** Module and local-symbol names derive from the
  basename (tas.c:731), so basenames must stay unique within the kernel
  and within libc. `arch/trivm/trap.c` next to `trap.c` would give two
  `trap$...` sets of locals in kernel.map.
- **Includes.** Quoted includes resolve relative to the including file
  (trc cpp.c, do_include), so `#include "arch/trivm/machine.h"` needs no
  `-I`. gensrcmk.sh passes no `-I` today; cc does accept one.
- **The `__FILE__` trap.** The kernel and libc must not use `__FILE__`.
  Host and inside paths differ, and today they don't use it (only
  assert.h does).
- **Path references a top-level move must update:**
  - `os/`: 294 references in 94 files, including the repository guide 24, the
    Makefile 24, tests/os 50, docs 40.
  - `tools/`: 57 in 25 files.
  - `emulator/`: 17 in 10 files.
  - `out/{trivm,tas,tld,trc,tfs,os}`: 118 in 21 files; those do not
    move.
