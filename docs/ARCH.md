# ARCH.md: making trinix portable

**Goal.**

- The same kernel, libc and userland should build for more than one
  machine.
- trivm, the balanced-ternary machine, stays the first and main target.
- The first binary target is riscv64 on QEMU `virt`, built with clang;
  x86_64 comes later.
- Everything stays in this repository, laid out so that splitting it
  later (`git subtree split` of trivm/, toolchain/ and trinix/) moves
  directories instead of rewriting them.

**This document is a plan.** Steps 0, A, B and C are done
(2026-11-27, marked below; B9 for the kernel); D, E and F are not.
"Before an RV64 kernel" at the end of step B and "Before an RV64 user
space" at the end of step C point to what is still missing.

- docs/ARCH-MAP.md has the audit behind it: every machine dependency,
  file by file, with line numbers at commit 2ebac74.
- The threads work (shared address spaces, futex, TLB shootdown,
  pthreads, malloc and stdio locks) has landed: os/kernel/thread.c,
  `struct tgroup`, `tlb_shootdown` in smp.c, os/lib/pthread.c. So has
  the BIOS in C (os/boot/bios.c, kernel slots A/B, `struct bootinfo`
  read by os/kernel/bootinfo.c). ARCH-MAP.md's "Since the audit" gives
  the new machine dependencies they brought. The tunable limits work
  (file table, procfs, the network core) has landed too (fd.c, ktab.c,
  sysctl.c, klimits.h).

## 1. What the audit found

**Sizes.**

| part | lines | of it machine-specific |
|---|---|---|
| kernel | 5964 | entry.tas (129) plus roughly 700-900 lines spread over 14 other files |
| libc | 8856 C + 773 asm | |
| Tryton runtime | 2795 | |
| programs | 10999 | |
| ports | 148 505 | |
| toolchain | 9072 | |
| emulator | 3401 | |

- **Kernel:** 46 lines with `MMIO()`, 39 that touch the trap frame, 15
  of page-table work outside mem.c, and about 40 literal word sizes.
- **libc:**
  - machine-specific: all 773 lines of asm, the trc runtime (rt.c,
    rt64.c, fp.c: 492 lines), and the ternary floating point (math.c,
    the float paths of stdio.c and stdlib.c, tools/trc/tfconv.c).
  - ternary on purpose: crypt.c, tnn.c, tlm.c, tlm_s.tas.
- **Programs:** 628 lines are trivm-only (tdb, insmod, kinstall, cc,
  fptest) and about 130 lines need fixing.

**Classified.**

- **(a) Mechanics** are already concentrated:
  - **No context switch.** The kernel has no per-process kernel stacks
    and no `swtch()`. A trap saves the user registers into `cur->tf`,
    the kernel runs to the end, and trap_return restores whichever
    frame `curtf` names.
  - **Blocking restarts.** A blocking system call re-executes TRAP
    (`pc - 3`).
  - **The machine is touched only in:**
    - entry.tas;
    - the trap-frame indices `tf[1..3]`, `tf[24]`, `tf[26..28]`;
    - the flat one-level page table with negative read-only PTEs and the
      kernel running on physical addresses;
    - the MMIO registers (kernel.h:9-43 at the audit, os/kernel/arch/trivm/machine.h
      since B2, and tnic.c's −80..−87);
    - the TRX and TOB3 formats (exec, insmod);
    - the signal frame (a raw copy of `tf`; since then with the
      signal mask above it, for sigreturn);
    - the core-dump register dump.
- **(b) The data model** is the real work. clang parses the kernel with
  2 errors and libc with 34, but meaning breaks in four places:
  1. **Literal word sizes:** `* 3`, `% 3`, 24 and 9 as byte counts, in
     about 40 kernel sites, malloc and stdarg.
  2. **Bytes in plain `char`:** net.c `get16`/`net_csum`, the resolver.
     These work only where `char` is unsigned: riscv64 yes, x86_64 no.
  3. **One code point per `char`:**
     - tty erase, pty UTF-8 conversion;
     - the sh line editor, `${#v}`;
     - Tryton's `str`, ty's escapes;
     - test programs.
  4. **The file system and object formats in words and trytes:** TFS
     blocks of 2187 trytes, 27-word inodes, DIRENT 27, TRX, core files.

  Smaller items:
  - `size_t` is signed;
  - `unsigned long` wraps at 2^32;
  - kprintf's `%d` reads a `long`;
  - htons is the identity, and sockaddr holds host-order numbers (Q11);
  - `mem.c`'s reference counts are a `char`.

  Printing trits is not a libc matter: stdio has no trit conversion (`t`
  in a format is only C99's `ptrdiff_t` length modifier, stdio.c:417).
  Only programs print trits (the boot logo, tdb, deco's base-27 view).
- **(c) Ternary on purpose:** 294 builtin calls.
  - Every one in ports/ has upstream code in an `#else`.
  - In os/lib only Tryton has a C fallback.
  - libtnn, tlm and crypt.c need one, or they stay trivm-only.
- **(d) Toolchain:**
  - **trivm-only:** trc, tas, tld; .tas files; `#pragma trc`; the trc
    runtime; TOB3 and TRX; the in-system build (gensrcmk.sh);
    tests/self/run.sh (byte-identical rebuild).
  - **Plain C clang already builds:** tools, emulator, the Tryton
    compiler.
  - **The rest** needs only the fixes above.

**The biggest obstacles, in order:**

1. **The text model.** Does a binary trinix use UTF-8 bytes, or
   something else? This touches the tty, sh, Tryton and the test
   programs (section 5, Q1).
2. **TFS and the executable and module formats on a binary machine**
   (Q2, Q4).
3. **libc's floating point:** printf, strtod and libm are ternary-FP
   only.
4. **crypto's `__trivm__` guard** also means "built without dropbear".
5. **Self-hosting** is a trivm property. A binary port is cross-built
   (Q3).

## 2. Layout

### Top level (final; step E)

```
trivm/          the machine: emulator sources, headers, test_tri    (was emulator/)
toolchain/      tas, tld, tldar.h, wio.h, trc/                      (was tools/ minus TFS)
trinix/         the OS
  kernel/         generic kernel
  kernel/arch/trivm/      entry, trap frame + syscall ABI, pmap, cpus, devices, binfmt
  kernel/arch/riscv64/    (second port)
  modules/        hello, inet4/ (generic)
  modules/        tnic.h (the NIC driver both machines share)
  modules/arch/trivm/     tnic.c (it as a loadable module; riscv64 links it in: kernel/arch/riscv64/tnic.c)
  boot/trivm/     bios.c start.tas (the firmware)
  lib/            portable libc, Tryton runtime (ty*.c), libtnn (tnn, tlm, tlmtok)
  lib/arch/trivm/ sys.tas crt0.tas fpu.tas string_s.tas tlm_s.tas rt.c rt64.c fp.c math.c fpconv.c
  include/        headers; arch-dependent ones dispatch to include/arch/<arch>/
  include/arch/trivm/     limits.h stdint.h stddef.h stdarg.h float.h setjmp.h tern.h
  tools/          tfs.c tfscore.h fsck.c (the TFS tools: they know trinix's format)
  bin/ sbin/ tests/ etc/ share/ www/
  install.sh mkdisk.sh gensrcmk.sh
ports/          unchanged (trinix's third-party userland)
nn/             unchanged (host side of the NN work)
tests/          unchanged at first (suites span the whole stack); see E4
docs/           unchanged
Makefile        includes trivm/trivm.mk, toolchain/toolchain.mk, trinix/trinix.mk
trinix.sh       unchanged
```

How it is decided:

- **Build dependencies** go one way only: trivm ← nothing, toolchain ←
  nothing, trinix ← toolchain (tools and two sources, see below), tests
  ← all.
- **Ports** depend on trinix's libc. They stay top-level because they
  may be shared by several OSes later.
- **TFS tools follow the file system.** tfs, tfscore.h and fsck move to
  trinix/ (TFS is trinix's), but wio.h stays in toolchain/. tas and tld
  use it, and fsck includes it from there.
- **Two sources cross trees on purpose** (trinix → toolchain):
  - tfconv.c (trc's exact float conversion, also in libc's printf and
    strtod);
  - wio.h.

  After a split, trinix would pin toolchain as a subtree or submodule
  (Q9).

### Mapping, before → after

Pure directory moves (every file inside moves; basenames unchanged):

| before | after |
|---|---|
| emulator/src/*, emulator/src/trivm/*.h | trivm/src/*, trivm/include/* |
| emulator/tests/test_tri.c | trivm/tests/test_tri.c |
| tools/tas/tas.c, tools/tld/tld.c, tools/tld/tldar.h, tools/wio.h | toolchain/ (same names) |
| tools/trc/* | toolchain/trc/* |
| tools/tfs.c, tools/tfscore.h, tools/fsck.c | trinix/tools/ (same names) |
| os/kernel/*.c, *.h | trinix/kernel/ (except the arch files below) |
| os/modules/hello.c, inet4.c, inet4/* | trinix/modules/ |
| os/lib/*.c | trinix/lib/ (except the arch files below) |
| os/include/** | trinix/include/** (+ arch files below) |
| os/bin/**, os/sbin/*, os/tests/*, os/etc/*, os/share/**, os/www/* | trinix/bin/**, trinix/sbin/*, ... |
| os/install.sh, os/mkdisk.sh, os/gensrcmk.sh | trinix/ |

Files that go into arch directories (steps B1-B7, C1, C2):

| before | after |
|---|---|
| os/kernel/entry.tas | trinix/kernel/arch/trivm/entry.tas |
| (part of kernel.h: MMIO map, EXC/IRQ, PAGE, USTACK, frame indices) | trinix/kernel/arch/trivm/machine.h (new) |
| (parts of trap.c, signal.c, proc.c, exec.c, core.c) | trinix/kernel/arch/trivm/mtrap.c (new) |
| (part of mem.c: flat table, PTE encoding, PTBR) | trinix/kernel/arch/trivm/pmap.c (new) |
| (part of smp.c: HARTID, IPI, HART_START, wfi, cas) | trinix/kernel/arch/trivm/mcpu.c (new) |
| (parts of main.c, bio.c, tty.c, random.c, procfs.c, proc.c: console, disk, clock, timer, IRQ controller, entropy, counters, host info) | trinix/kernel/arch/trivm/mdev.c (new) |
| (part of exec.c: TRX header and segments) | trinix/kernel/arch/trivm/binfmt.c (new) |
| os/modules/tnic.c | trinix/modules/arch/trivm/tnic.c |
| os/boot/bios.c, start.tas | trinix/boot/trivm/ |
| os/lib/sys.tas, crt0.tas, fpu.tas, string_s.tas, tlm_s.tas | trinix/lib/arch/trivm/ |
| os/lib/rt.c, rt64.c, fp.c, math.c | trinix/lib/arch/trivm/ |
| os/include/limits.h, stdint.h, stddef.h, stdarg.h, float.h, setjmp.h | bodies → trinix/include/arch/trivm/; the top-level file becomes a dispatcher |

Rules for the new files:

- **Basenames are unique** (mtrap, mcpu, mdev, pmap, binfmt). tas names
  objects and local symbols by basename (tools/tas/tas.c:731), so an
  `arch/trivm/trap.c` would collide with `trap.c` in kernel.map and in
  crash reports.
- **Arch headers are chosen by the compiler's predefine**, not by `-I`,
  so trc, cc and gensrcmk.sh need no new flags:

  ```c
  #if defined(__trivm__)
  #include "arch/trivm/machine.h"
  #elif defined(__trinix_archcheck__)
  #include "arch/null/machine.h"      /* step 0.2: prototypes only */
  #elif defined(__riscv) && __riscv_xlen == 64
  #include "arch/riscv64/machine.h"
  #else
  #error "trinix: unknown machine"
  #endif
  ```

  The check comes before the binary machines: clang runs it with
  `--target=riscv64-unknown-elf`, so `__riscv` is defined there too.
  kernel.h has no riscv64 line until that file exists (gensrcmk.sh
  would list a missing header as a prerequisite).

  Quoted includes resolve relative to the including file (trc cpp.c, do_include),
  and so do clang's.

### The kernel's arch interface

The generic kernel includes "kernel.h". kernel.h includes the arch's
machine.h, which defines the constants and either macros or prototypes
for the calls below. trivm keeps most of them as macros over MMIO, so
the generated code stays as it is.

```c
/* constants (machine.h) */
PAGE                 /* 2187 trytes on trivm, 4096 bytes on riscv64 */
WORD                 /* sizeof(long): 3 on trivm, 8 on LP64 */
USER_LO, USER_TOP, USTACK_MAX
TF_WORDS             /* trap frame size in words */
NCPU, KSTACK_PAGES

/* boot, power, memory */
long  arch_memsize(void);                 /* MEMSZ / the DTB */
char *P2V(long pa);  long V2P(void *va);  /* identity on trivm */
void  arch_halt(long code);               /* HALT / SBI SRST */

/* traps and the system call ABI (mtrap.c) */
struct trapinfo { int kind; long val; int from_user; };
void  arch_trapinfo(struct trapinfo *t);  /* ECAUSE, EVAL, ESTAT / scause, stval, sstatus */
long  arch_sysno(long *tf, struct trapinfo *t);   /* TRAP operand / a7 */
long  arch_sysarg(long *tf, int i);       /* tf[1..3] / a0..a5 */
void  arch_sysret(long *tf, long r);      /* tf[1] / a0 */
void  arch_restart(long *tf);             /* re-run the call: pc -= 3 / keep sepc */
void  arch_unrestart(long *tf);           /* msleep, pause: the call is done */
void  arch_fork_frame(long *child, long *parent);  /* copy; the child gets 0 */
int   arch_exec_frame(struct proc *p, long entry, long sp);
long  arch_exec_stack(struct proc *p, ...);  /* argc/argv/envp in the machine's word */
int   arch_sig_push(struct proc *p, int sig, long handler);  /* frame on the user stack */
int   arch_sig_pop(struct proc *p);       /* sigreturn */
int   arch_core_regs(struct proc *p, long *r, int max);
void  trap_return(void);                  /* entry.tas: never returns */

/* address spaces (pmap.c); the generic uvm_* code in mem.c uses only these */
struct pmap;                              /* trivm: the flat table; riscv64: Sv39 root */
struct pmap *pmap_create(void);
void  pmap_destroy(struct pmap *pm);
int   pmap_enter(struct pmap *pm, long va, long frame, int prot);  /* PROT_R/W/X */
void  pmap_remove(struct pmap *pm, long va);
long  pmap_lookup(struct pmap *pm, long va, int *prot);   /* frame or 0 */
long  pmap_next(struct pmap *pm, long va);                /* next mapped page, iteration */
void  pmap_activate(struct pmap *pm);     /* PTBR write / satp + sfence.vma */
void  pmap_shootdown(struct pmap *pm, long va);  /* the threads work's TLB shootdown */

/* harts (mcpu.c) */
long  arch_hartid(void);   int arch_nharts(void);
void  arch_start_hart(int h, long stack_top);   /* HART_PC + HART_START / SBI HSM */
void  arch_ipi(int h);     void arch_wfi(void);
long  arch_cas(long *p, long old, long nw);     /* CAS / __atomic_compare_exchange */
void  arch_set_frame(long tf);            /* SCRATCH1 / sscratch, for the trap entry */

/* devices (mdev.c); the drivers that are already modules stay modules */
long  arch_clock_ms(void);  long arch_epoch(void);   void arch_timer_start(long ms);
int   arch_irq_next(void);                /* pending IRQ, acknowledged; 0 none */
void  arch_cons_putc(int c);  long arch_cons_getc(void);  void arch_cons_winsize(long *ws);
void  arch_cons_onlcr(long on);           /* CON_MODE: the console's newline is CR LF on the host */
int   arch_disk_rw(long blk, void *buf, int write);  long arch_disk_blocks(void);
unsigned arch_entropy32(void);            /* ENTROPY / virtio-rng, Zkr seed */
long  arch_instret(int user);  long arch_idle_ms(void);
void  arch_mon_hint(long nproc, long free_frames);   /* no-op elsewhere */
void  arch_cpuinfo(void (*put)(char *));  /* /proc/cpuinfo text */
struct bootinfo *arch_bootinfo(void);    /* see "Boot information" below */

/* executables (binfmt.c) */
int   binfmt_load(struct proc *p, struct inode *ip, long *entry);  /* TRX / ELF64 */
```

**As built (steps B1-B7):** the names that differ from this sketch
(finer device accessors, `long pt` instead of `struct pmap *`, three
protection levels, no `struct trapinfo`, no mcpu.c on trivm) are listed
in docs/ARCH-LOG.md with the reasons. B8 added `pmap_next(pt, pg, end)`
(a range, not a `struct pmap *`), `arch_cpuinfo(part)` and
`arch_meminfo()` in mdev.c instead of `arch_cpuinfo(put)`, and
`arch_disk_io(DISK_READ or DISK_WRITE, blk, buf)` instead of
`arch_disk_rw`.

**Boot information.** `struct bootinfo` (`<sys/boot.h>`, generic) is
what every machine's boot path hands the generic kernel: memory size,
harts, devices present, the boot argument line, the kernel slot and
why it was chosen. The kernel reads it once (bootinfo.c) and nothing
else asks firmware or probes for those facts; `arch_memsize`,
`arch_nharts` and the boot arguments become reads of it.

- **trivm:** the BIOS fills it at physical 729 (page 0) before it jumps
  to the kernel (os/boot/trivm/bios.c, docs/OS.md "Boot"). Done; since
  step B3 mem.c, smp.c and procfs.c take memory, harts and the boot
  arguments from it (`bootinfo_memsz`, `bootinfo_nharts`,
  `bootinfo_args`), and only bootinfo.c probes, when there is none.
- **riscv64:** OpenSBI starts the kernel in S mode with a0 = hart id and
  a1 = the device tree. arch/riscv64's early code fills the same
  structure from the DTB: `/memory` (reg), the `/cpus` nodes (harts),
  `/chosen/bootargs`, `/chosen/stdout-path` (the console: a 16550
  UART), virtio-mmio nodes for the disk and the NIC, goldfish-rtc,
  virtio-rng or Zkr for entropy; the timer is SBI's. The slot fields
  stay 0 (QEMU loads one kernel) until our own loader runs before the
  kernel, as trivm's BIOS does; that loader would read the same boot
  block (in bytes, ARCH §5 Q2).
- **x86_64:** the same from multiboot2 or a UEFI stub.

**What stays generic:**

- processes, the scheduler, sleep/wakeup and restart;
- the BKL protocol and the unlocked windows;
- the syscall switch, uvm_* logic, copyin and copyout;
- files, pipes, TFS, the buffer cache, ttys and ptys, signals' policy,
  /proc;
- the network core and inet4;
- module bookkeeping.

**IRQ numbers** stay logical (`IRQ_TIMER`, `IRQ_CON`, `IRQ_IPI`,
`IRQ_NET`): the arch maps its interrupt controller onto them.

**Text and bytes in the kernel:**

- **Bytes:** a `typedef unsigned char u8` for wire bytes (net.c, inet4,
  random output). On trivm `unsigned char` holds 0..19682, so the change
  is safe there.
- **Text:** stays plain `char`. A text unit is a code point on trivm and
  a UTF-8 byte on a binary machine. The tty's erase and the pty
  conversion go through two small helpers that are trivial on trivm:
  - `tty_charlen`: how many units the last character took;
  - `pty_bytes`: the identity on a byte machine.

### The libc split

- **arch/trivm:**
  - the system call stubs, `__sigtramp`, setjmp/longjmp (sys.tas);
  - crt0;
  - the asm string and tlm kernels;
  - the trc runtime (rt.c, rt64.c, fp.c);
  - the ternary libm (math.c);
  - the floating-point formatting glue around tfconv.c;
  - the data-model headers.
- **arch/riscv64 (new):**
  - stubs (`ecall`, ~150 lines of asm), crt0, setjmp;
  - C string functions;
  - a binary libm, binary printf/strtod float paths (a port of an
    MIT-licensed implementation, Q6);
  - the compiler's own stdarg.h, stddef.h, stdint.h, limits.h, float.h.
- **Generic:**
  - stdio and stdlib without their float paths;
  - unix, posix, socket, regex, glob, pwd, time, termcap, string;
  - the Tryton runtime;
  - libtnn with a portable C path.
- **`tern.h` (new, include/tern.h)** gives `t_dot`, `t_ext`, `t_shl`, ...:
  - the builtins on trivm (include/arch/trivm/tern.h);
  - generic C on other machines, in include/tern.h itself, taken from
    tyrt.c:480 and later.

  tnn.c, tlm.c, crypt.c and tryton.h use it, so the ternary code is
  exact everywhere and fast on trivm.
- **Atomics for the threads work:** `<arch/atomic.h>`, with `cas` on
  trivm and `__atomic` builtins elsewhere. pthread and futex code use
  only that header.

## 3. Staged refactor

Rules for every step:

- `make test` is green (rc=0), and each step is one commit or a short
  series that can be reviewed alone.
- docs/OS.md, TOOLCHAIN.md and CONTRIBUTING.md change in the same commit when
  a step touches what they describe.
- **Steps marked "same image" must leave the build byte-identical to the
  one before the step.** That is a stronger check than the suites, and it
  is cheap: build before and after, then `cmp`. Two details:
  - `os/kernel/version.h` carries the commit count, hash and a dirty
    flag into procfs.o. Compare the objects without it: `out/os/kernel/*.o`
    except procfs.o, `out/os/lib/*.o`, libc.a, crt0.o and kernel.map
    (the version string keeps its length, so addresses do not move).
    Or hold version.h fixed for both builds.
  - A step that only moves files keeps the objects identical as long as
    the basenames and the link order stay.
  - **tests/arch/sameimage.sh [REV]** does the whole check: it builds
    REV (default HEAD) and the working tree, each copied into
    out/sameimage/ and built from an empty out/ with git hidden (so
    version.h is the same on both sides), and compares every .tas, .o,
    .a and .trx under out/os plus kernel.trx, bios.trx, kernel.map and
    src.mk. It lists what differs. A move changes the source path in
    the comment line trc writes at the top of a .tas, and src.mk's
    paths, but no object.

### Step 0: before anything (no dependency on the threads work)

- **0.1 This document**, reviewed by the maintainer, and answers to the open
  questions in section 5. Q1-Q3 change steps D and F.
- **0.2 A clang syntax check of the generic sources.**
  - Add `tests/arch/clang.sh` to `make test-quick`. It skips without
    clang, and runs `clang -fsyntax-only --target=riscv64-unknown-elf
    -ffreestanding -nostdinc` over the generic kernel and libc files
    with a stub `arch/null/machine.h`.
  - At first it allows a known list of failures, which shrinks with each
    step.
  - It keeps trc-only syntax from creeping back. It touches no
    kernel/libc code.
  - **Done (2026-11-27):** `make archcheck`, in `make test-quick` and
    the `arch` suite; 684 files, 33 known errors. docs/ARCH-LOG.md has
    what and how.
- **0.3 Ports: separate "the OS" from "the machine"** (ports only):
  - Blocks that are OS gaps, fixes or features move from `__trivm__` to
    `__trinix__`, or lose their guard: sbase rev.c:28 and tar.c,
    pdpmake `-j`, neatvi cursor keys and AF_UNIX, tls `uptime()`.
  - trc predefines `__trinix__` too, and the clang build passes
    `-D__trinix__`.
  - crypto's guard is split into "ternary paths" and "standalone,
    without dropbear" (the PRNG and SHA-1 switches).
  - tls.h's pragma gets its `#ifdef`.
  - **Risk:** the ssh, crypto, zip and tty suites cover it.
  - **Done (2026-11-27):** OS blocks under `__trinix__`, trc limits under
    `__TRC__`, the build byte-identical. docs/ARCH-LOG.md has the list
    and the evidence.

### Step A: build plumbing (no dependency on the threads work)

- **A1. install.sh and gensrcmk.sh walk directories** instead of the
  hard-coded lists at install.sh:15-17 and 69-71.
  - /usr/src mirrors the repository's os/ subtree (kernel/,
    kernel/arch/trivm/, lib/arch/trivm/, ...), and gensrcmk.sh writes
    rules for subdirectories.
  - **Risk:** selfhost. The inside link order must equal the host's;
    both still come from `KERN_C` and `LIBC_C`, which now carry paths.
  - **Same image.**
  - **Done (2026-11-27):** the scripts list no files; a trial move of
    math.c into os/lib/arch/trivm/ needed only a Makefile edit.
    docs/ARCH-LOG.md has the details.

### Step B: the kernel (after the threads work has landed on main)

- **B1. Pure moves:** entry.tas → os/kernel/arch/trivm/; tnic.c →
  os/modules/arch/trivm/; bios.c and start.tas → os/boot/trivm/.
  - The Makefile follows (a `srcof` directory and a pattern rule; the
    scripts need nothing since step A), along with CONTRIBUTING.md's map.
    Objects stay flat in out/os/{kernel,modules,boot}: install.sh copies
    out/os/modules/*.o without recursing, and tas names objects by
    basename anyway.
  - An existing image updated with `make install` gets the new
    /usr/src/Makefile, but not a moved file whose mtime the move kept
    (install.sh copies only files newer than the last install). Touch
    the moved files; new images are not affected.
  - **Same image.**
  - **Done (2026-11-27):** as planned; docs/ARCH-LOG.md has the
    evidence.
- **B2. machine.h:**
  - The MMIO map, EXC/IRQ numbers, PAGE, USTACK_*, ESTAT_USER, NCPU and
    KSTACK_PAGES move out of kernel.h.
    **Done (2026-11-27)**, with arch/null/machine.h for the check.
  - `tf[1]`, `tf[24]`, `tf[26]`, `tf[27]`, `tf[28]` become `TF_A1`,
    `TF_SP`, `TF_LR`, `TF_PC`, `TF_ST`.
    **Done (2026-11-27)**, with `TF_A2..A4`, `TF_FP`, `TF_WORDS`,
    `TF_NREGS` and `TRAP_LEN`.
  - `WORD` replaces the literal 3 wherever the 3 means
    `sizeof(long)`: about 40 kernel sites (ARCH-MAP.md lists them).
    **Done (2026-11-27):** 48 lines in 15 files.
  - **Same image** (trc folds the constants).
- **B3. Devices behind names:**
  - Every `MMIO()` in generic files becomes an `arch_*` macro from the
    list above: console, clock, timer, IRQ, disk, entropy, counters, host
    info, boot arguments.
  - **Same image** where they stay macros.
  - mdev.c gets the few that are functions: cpuinfo text, host info.
    **Done (2026-11-27):** arch/trivm/mdev.c (`arch_cpuinfo`,
    `arch_meminfo`); the short names (machine, CPU model, firmware,
    units) are machine.h strings.
  - **Done (2026-11-27)** as machine.h macros for every `MMIO()` of the
    generic kernel, trap registers, PTBR and harts included; no mdev.c
    yet. Memory, harts and boot arguments come from bootinfo.
- **B4. The trap frame and the system call ABI (mtrap.c):**
  - trap() decoding, syscall number and arguments, restart and
    unrestart;
  - fork's frame, exec's registers and stack;
  - the signal frame push and sigreturn, the core registers.
  - **Risk:** signals, restart, core dumps. The os, tty and ssh suites
    cover them. Benchmark one `make -j4` inside trinix before and after;
    the extra calls should not show.
  - **Done (2026-11-27):** mtrap.c has the frames and ESTAT; the system
    call's arguments, result and restart are machine.h macros.
- **B5. pmap (pmap.c):**
  - mem.c keeps the frames and the uvm_* logic, and talks to the page
    table only through pmap_*. The flat table, the negative read-only
    PTEs and the PTBR flush move into pmap.c.
  - **This is the step that meets the threads work most:** shared
    address spaces and TLB shootdown both land in pmap_*.
  - **Risk:** fork, exec, stack growth, sbrk, page-table pooling. The
    os, smp and self suites plus a fork/exec stress loop at 4 harts
    cover it.
  - **Done (2026-11-27):** pmap.c (`pmap_create`, `_destroy`,
    `_lookup`, `_enter`, `_remove`); the handle stays a `long`.
- **B6. Harts (mcpu.c):** HARTID, NHARTS, HART_START, IPI, wfi, cas and
  the SCRATCH1 frame write. The BKL code itself stays in smp.c.
  - **Done (2026-11-27)** as machine.h macros; trivm needs no mcpu.c.
- **B7. Executable and core formats:**
  - exec.c keeps `#!`, the argument collection and the commit;
    binfmt.c reads TRX.
  - core.c gets a machine id word in its header, which tdb checks.
  - **Done (2026-11-27):** binfmt.c's `binfmt_load`; core word 37 is
    the machine (3^9 on trivm).
- **B8. Kernel data-model cleanups:**
  - `u8` for wire bytes (net.c, inet4); **done (2026-11-27)**, with
    tnic.c and the netdev, sockops and protocol callback signatures;
  - `fref` as `short`; **done (2026-11-27)** as machine.h's `refcnt_t`
    instead: `char` on trivm (a tryte holds 9841; a `short` is a word
    there and would triple the 59049-entry table), `short` on the null
    machine; the same image;
  - kprintf: `%d` reads `int`, `%ld` reads `long`, all callers fixed;
    under `#ifndef __TRC__` it gets a format attribute so clang's
    `-Wformat` checks it; **done (2026-11-27)**, the arch check runs
    kernel and module files with `-Werror=format`;
  - the TFS geometry written as `BSIZE = BWORDS * WORD`, inode size as
    `sizeof(struct dinode)`, DIRENT as `WORD + DIRSIZ`. On trivm the
    values are unchanged.
    **Done (2026-11-27)**, the inode as `DINODE_WORDS` words (trc's
    `sizeof` is not needed); the same image.
  - **Same image** only for the TFS constants. `fref` as `short` and
    `u8` for wire bytes change the code trc emits (unsigned-char
    arithmetic in the checksum and TCP paths): time an inet transfer
    before and after. (Done: +0.6% instructions a byte.)
  - **Also done with B8 (2026-11-27),** the gaps B1-B7 left: `P2V` and
    `V2P`; `pmap_next` and mem.c's `uvm_next`, so no generic loop runs
    to `NPAGES`; the disk's commands as `DISK_READ`/`DISK_WRITE`; the
    core header sized by `CORE_NREGS`; the machine's texts in
    arch/trivm/mdev.c and machine.h names. docs/ARCH-LOG.md has each
    with its evidence.
- **B9. Generic files pass the clang check (0.2)** with an empty
  failure list.
  - **Done for the kernel (2026-11-27):** fs.c declares `bmap` before
    its first use; no kernel or module file has an allowlist entry (31
    entries left, all libc, programs and ports: steps C5 and D1).

### Before an RV64 kernel

docs/ARCH-PORT.md "What the kernel still assumes" lists what step B
left for the port (2026-11-27).

### Step C: libc (after the threads work)

- **C1. Pure moves:** sys.tas, crt0.tas, fpu.tas, string_s.tas,
  tlm_s.tas, rt.c, rt64.c, fp.c and math.c go to os/lib/arch/trivm/.
  - The kernel's `rt.o`, tests/cc and selfhost's math.c reference
    follow.
  - **Same image** (libc.a member order kept).
  - **Done (2026-11-27):** as planned; docs/ARCH-LOG-LIBC.md has the
    evidence.
- **C2. Data-model headers:**
  - The bodies of limits.h, stdint.h, stddef.h, stdarg.h, float.h and
    setjmp.h move to include/arch/trivm/; the top-level headers
    dispatch. install.sh copies the new directory.
  - **Same image.**
  - **Done (2026-11-27):** the six bodies in os/include/arch/trivm/,
    the null machine's in os/include/arch/null/ (the compiler's own
    types, for the clang check); docs/ARCH-LOG-LIBC.md has the details.
- **C3. `tern.h` and the portable C paths:**
  - crypt.c gets a plain SHA-512 under `#else`.
  - tnn.c and tlm.c use `t_*`.
  - tlm_s.tas gets a C twin, used when not on trivm.
  - string.c gets C strlen, strcmp, memcpy and memset when not on
    trivm.
  - **Test:** a new host-side check compiles tnn.c and tlm.c with the
    host cc and compares logits with the trivm run. The nn and trilm
    suites already have the reference.
  - **Same image** on trivm.
  - **Done (2026-11-27)** with crypt.c on `t_*` too (exact, slow; no
    plain SHA-512 yet), the names `t_ext` and `t_ins`, and the host
    check tests/arch/tern.sh (suite `tern`); tlm.c's model file is not
    read on the host (see ARCH-LOG-LIBC.md). That file has the rest.
- **C4. Float formatting behind an interface:** stdio's fmt_float and
  stdlib's strtod call `__fp_digits` and `__fp_from_dec`, implemented
  in arch/trivm with tfconv.c. The binary implementation comes with the
  second port.
  - **Done (2026-11-27):** os/lib/fpconv.h (`__fp_digits`,
    `__fp_digits_len`, `__fp_from_dec`, `__fpf_from_dec`, `__fp_nan`,
    `__fpf_nan`), implemented by os/lib/arch/trivm/fpconv.c; not the
    same image (docs/ARCH-LOG-LIBC.md).
- **C5. libc data model:**
  - malloc uses `WORD` (after the threads work's locking lands);
  - qsort's comparator is `const void *`;
  - the network ABI stays as it is unless Q11 says otherwise;
  - the resolver uses `unsigned char`;
  - `size_t` stays signed on trivm. Code that tests `size_t < 0` is
    found (with clang's `-Wtype-limits` in the 0.2 check) and fixed.
  - **Done (2026-11-27):** the const prototypes (qsort, bsearch,
    tsearch, <string.h>, <strings.h>), the missing includes, malloc in
    `WORD`, the resolver's bytes, open/openat/ioctl through stdarg; no
    `size_t < 0` test was found. The clang allowlist is down from 31
    entries to 3, all programs (D1). docs/ARCH-LOG-LIBC.md has the rest.

### Before an RV64 user space

docs/ARCH-PORT.md "What libc and the programs still assume" lists what
step C left (2026-11-27); docs/ARCH-LOG-LIBC.md has what C did.

### Step D: userland and ports

- **D1. Programs:**
  - top and df take the page and block sizes from sysconf and statvfs;
  - test programs that put code points in `char` become trivm-only
    tests, or get UTF-8 twins;
  - **Tryton's generated C casts every boxed element to `long`**
    (os/bin/ty/ops.c:99). This is a real LP64 bug, reproduced: for
    `x = [a < 2, True]` the host-built ty emits
    `ty_lit(2, (((g_a < 2L))), (1))`, two `int`s that `ty_lit(long n,
    ...)` reads back as `long`.
- **D2. The text model**, as Q1 decides:
  - a UTF-8 helper header for sh's line editor and `${#v}`, ty's
    escapes and Tryton's `str` (index by character).
  - On trivm the helpers are the identity, so the suites stay as they
    are.
  - This is the largest userland item. It can wait for the second port.

### Step E: top-level layout (last, in a quiet window: no other work in flight)

- **E1:** emulator/ → trivm/.
- **E2:** tools/ → toolchain/, plus trinix/tools/ for tfs, tfscore.h
  and fsck.c.
- **E3:** os/ → trinix/.
- **E4:** the Makefile split into trivm.mk, toolchain.mk and trinix.mk.
  The suites stay in tests/. Moving isa, net and tri to trivm/tests and
  cc to toolchain/tests is optional; it needs only path changes.
- **How:**
  - one `git mv` commit per tree, followed by a commit that rewrites
    path references with a script, then a grep that must find no stale
    `os/`, `tools/` or `emulator/` paths;
  - out/ keeps its layout, so the 118 references to `out/...` stay.
- **Size:**
  - `os/`: 294 references in 94 files;
  - `tools/`: 57 in 25;
  - `emulator/`: 17 in 10.
- **Risks:**
  - install.sh and /usr/src paths (already directory-driven after A1);
  - .gitignore;
  - `git log --follow` continuity (moves get commits of their own);
  - docs links.
- **Alternative:** E could also run first, while nothing else is moving.
  That depends only on when the threads work lands, not on the code.

### Step F: the second port (section 4, docs/ARCH-PORT.md)

`ARCH=riscv64` in the Makefile, output in out/riscv64/. A new suite
boots trinix in QEMU with an image made by `tfs --arch riscv64`; it is
skipped when qemu-system-riscv64 is missing.

As built (2026-11-27), after the decision for our own toolchain and
trivm's RV64 core instead of clang and QEMU: `make buildkernel
buildworld TARGET=riscv64` into out/riscv64 (os/rv64.mk until
2026-11-28), an image by `tfs mkfs8`
(`MACHINE=riscv64 sh os/mkdisk.sh`), suite `rv64os` boots it in `trivm -m rv64` to sh.
docs/ARCH-PORT.md "The RV64 port (as built)".

## 4. A second port

docs/ARCH-PORT.md says what riscv64 on QEMU virt (the reference) and
later x86_64 need beyond steps A-E: toolchain, boot, traps, MMU, devices,
executables, modules, TFS, libc floating point, and which userland and
ports run unchanged. In short: about 4400 new lines for riscv64, 1500
of them ported (libm, float printing). x86_64 costs about twice riscv64's
arch work.

## 5. Open questions

### Decisions (2026-11-27)

1. Text on binary machines: UTF-8 (`char` is a byte).
2. TFS on binary: the same logical layout, in bytes and the machine's
   word, with a magic of its own.
3. Self-hosting is wanted on binary machines too. The port is built with
   our own toolchain retargeted (a trc backend, an assembler and tld for
   the binary ISA), not with clang; clang stays a syntax and reference
   check. Self-hosting then follows as it did on trivm.
4. Drivers: linked into the kernel image first; loadable modules where
   the retargeted tld can relocate them as it does on trivm.
5. `__trinix__` (the OS) next to `__trivm__` (the ternary machine); a
   binary machine has its own macro (the ISA's usual one, e.g.
   `__riscv`, predefined by the retargeted trc too), and the data model
   is read from a header, not from the machine name.
6. libm and float printing for binary: our own code, tested against the
   host's libm as the ternary versions are against CPython.
7. Ternary programs (tnn, trilm, Tryton's tnn) run on binary machines
   through the portable `tern.h` emulation, as a cross-check.

1. **Text on binary machines.**
   - Is `char` a UTF-8 byte (the usual Unix choice; tty, sh and Tryton's
     `str` need UTF-8 awareness), or does trinix keep "one code point
     per unit" with a 32-bit text type?
   - Recommended: UTF-8. The byte view (tbytes, x-tbytes) then becomes
     the exchange format with trivm and the identity on binary.
2. **TFS on binary.**
   - Is the same logical layout with the machine's word (8 bytes) and
     4096-byte blocks acceptable, as a format with its own magic?
   - Or must images be readable by both machines? That would mean a
     byte-exact codec of the ternary format, as the host tfs has today.
3. **Self-hosting on binary.** Is a cross-built port (clang on the host)
   acceptable? Otherwise it needs a compiler inside: a trc backend for
   riscv64, or a ported small compiler.
4. **Modules on binary.** Built-in drivers first? Then an in-kernel ELF
   relocator, or a linker in userland as trivm has?
5. **Macros.** `__trinix__` for "the OS" next to `__trivm__` for "the
   machine": is that the naming wanted, with trc predefining both?
6. **The libm and printf for binary FP.**
   - Ported (musl's are MIT), or written?
   - Exactness tests against the host's libm, as the ternary versions
     are tested against CPython?
7. **Ternary programs on binary.** Should tnn, trilm and Tryton's tnn
   module run there through `tern.h` (exact, slow, a good cross-check),
   or stay trivm-only?
8. **When to do step E.** Last, as planned, or first in a quiet window?
   Should tests/ be split per tree now or at split time?
9. **tfconv.c's home.** It is the compiler's code that libc also uses.
   Should it stay in toolchain/ (trinix pins toolchain), or be copied
   into trinix/lib/arch/trivm/ at split time?
10. **The syscall ABI.** Keep trinix's own numbers and conventions on
    riscv64? Recommended: yes. Nothing outside trinix runs on it.
11. **The network ABI.** Today sockaddr carries host-order numbers,
    htons is the identity, and the kernel (net.c, inet4) builds wire
    bytes arithmetically. Programs read `*(long *)h->h_addr` (ping.c:50,
    wget.c:50, nc.c:76, and the original httpd client). Keeping this ABI on every machine
    needs no change: ports call htons anyway. Moving to standard
    network-order sockaddrs means changing the kernel's sockaddr
    handling, libc and those four programs together. Recommended: keep
    it.
