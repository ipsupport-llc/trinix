# Contributing to trivm and trinix

This file is for anyone (person or AI agent) who changes this repository:
why it exists, how it is laid out, the rules that keep it working, and
how to find a bug. Read the **Why** and **Rules** sections before you
touch anything. The documents in docs/ are the contracts; this file is
the map and the field guide.

## Why this project exists

**The question.** What does a computer look like if it is built on
balanced ternary digits (trits: −1, 0, +1) instead of bits, all the way
up: instruction set, C compiler, a Unix-like OS, networking, a high-level
language? docs/ARCHITECTURE.md gives the arguments for ternary (radix
economy, free sign, one comparison flag, rounding by truncation, signed
addresses). This repository answers the question by building the whole
stack and keeping it honest with tests.

**The rule that keeps it honest: self-hosting.** trinix compiles its own
toolchain, libc and kernel, byte-identically to the host build
(tests/self/run.sh). Anything we add must survive being compiled by
trc and run on trivm, not just on the host.

**Where it is going: natively ternary neural networks.** A ternary
weight is exactly one trit. The ISA has `TDOT` (27 ternary
multiply-adds in one instruction) and `TSUM`, so a network whose weights
were *trained* ternary (BitNet b1.58, TriLM) runs on this machine with
no quantization step and exact integer arithmetic. The milestones:
- done: a digits MLP (on digits the trainer draws itself), logits equal
  to the host's (`make test`, suite `nn`); TriLM 99M generating text
  inside trinix, the generation loop in Tryton (suite `trilm`);
- done: TriLM 99M generating text inside trinix, the generation loop in
  Tryton, logits equal to the host reference's (`make trilm`, suite
  `trilm`, nn/README.md);
- next: bigger TriLMs, then Microsoft's BitNet b1.58 2B4T, on 4 harts.

Every lower layer exists to make that possible and pleasant: a real
Unix-like OS (processes, files, pipes, signals, /proc, users, SMP), a network
(to fetch models, to ssh in), a Python-like language (Tryton) to write
the model code in, and a fast compiler.

**The language goal: Tryton.** A statically typed subset of Python that
compiles to C (then trc). Every Tryton program must print exactly what
CPython prints (CPython is the test oracle), so programs run unchanged
on the Mac and inside trinix.

## Rules (hard)

These come from real breakage. Do not relax them.

1. **Build with** `make toolchain buildkernel buildworld`. Plain `make`
   only prints help.
2. **Never run `make all` or anything that writes `out/disk-*.img`.** That
   image is the developer's working trinix with their own files, and an
   emulator may be running on it right now. Tests make their own images
   (`out/test-*.img`); run-all.sh deletes a suite's images as soon as
   it ends, green or red (run the suite alone to keep its image).
3. **Test before every commit:** `make test > /tmp/NAME.out 2>&1; echo rc=$?`.
   Commit only when rc=0, and chain it (`... && git commit`) so a red run
   can't slip through. Never pipe `make test` through `tail`: that hides
   the exit status. Every suite runs in parallel; the whole run takes
   2-8 minutes.
4. **Branch `main`.** All work lands on main: work on a branch from
   main; it is merged back after review.
5. **English** for code comments, docs and commit messages, plain and
   short (no marketing, no filler).
6. **Files stay under ~600 lines.** Split by topic when one grows past
   that (os/bin/sh/, os/bin/ty/, os/modules/inet4/ are examples).
7. **Tests wait for events, not time.** No fixed `sleep`s between inputs:
   use tests/lib/drive.py (`?REGEX` waits for an output line) or wait
   for a port, a file, a job. A loaded host must only make tests slower,
   never red. Any intermittent failure is a race until proven otherwise.
8. **Be kind to the host.** Emulator runs are CPU-heavy: time-limit
   them (`timeout`), don't leave background processes behind (check
   `pgrep trivm`, `pgrep -x yes`), use self-terminating load generators
   (`timeout 300 yes > /dev/null &`), delete scratch images (one image
   is 115 MB).
9. **Contracts live in docs/.** ISA.md (machine; ISA-RV64.md the RV64 one), OS.md (kernel and
   system calls), NET.md (network), TOOLCHAIN.md (tas, tld, trc, cc,
   formats), TRYTON.md (language), PKG.md (packages), ARCH.md (the plan
   for other machines; ARCH-MAP.md is its audit, ARCH-PORT.md the second
   machine, ARCH-LOG.md and ARCH-LOG-LIBC.md what the finished steps
   did). Change the doc in the same commit as the code it describes.
10. **Upstream code** (ports/) keeps its license files; the first
    commits of a port are the unmodified sources, and our changes sit
    under an `#ifdef` where practical: `__trivm__` for the ternary
    machine (trytes, code points in `char`, trit arithmetic, `#pragma
    trc`), `__trinix__` for the OS (its gaps, fixes and features, wanted
    on any machine), `__TRC__` for trc's own limits. trc predefines all
    three.

## The repository

| path | what | why it is there |
|---|---|---|
| `trinix.sh` | build what changed, install into out/disk-MACHINE.img, boot | the entry point (`--arch M`, `--fresh`, `--disk N`, `--cpus N`, `-N h:g`, `--nonet`) |
| `Makefile` | host tools, kernel, libc, programs, ports, `make test` | one build for everything; `make help` lists targets |
| `emulator/` | the emulator `trivm`, one program for both machines | src/main.c picks the machine; src/host.h is all it needs from the host OS (console, waiting, sockets, time, entropy), host/posix.c for macOS and Linux, host/win32.c for Windows (`make emulator-windows`); launcher/ the release launchers (trinix for macOS and Linux, trinix.ps1 and trinix.cmd for Windows); src/trivm/ the ternary one: cpu.c (decode cache, execution), dev.c (MMIO devices, console, disk, clock), fpu.c, mon.c (status line), crash.c (crash reports with symbols), net.c (the NIC's DMA to tryte memory), tri.c (trit arithmetic), main.c, and its headers; src/rv64/ the binary machine, `trivm -m rv64` (docs/ISA-RV64.md); src/slirp/ the user-mode network gateway and the NIC (nic.c) both use; src/disk.c the disk image both use (opened, flushed onto the host's disk, closed); tests/test_tri.c |
| `tools/tas/` | assembler: tas.c and tas.h the core, trivm.c and rv64.c (+ rv64d.c directives, rv64f.c F and D, rv64enc.h encodings, shared with tld) a machine each | `.tas` → TOB3 (trivm) or TOB8 (riscv64) objects |
| `tools/tld/` | linker: tld.c and tld.h the core (libraries `-A`, relocatable links `-r`, maps `-M`/`-K`, tldar.h the archive index), trivm.c and rv64.c a machine each | TRX executables (trivm), static ELF64 (riscv64) |
| `tools/trc/` | the C compiler | the front end at the top (lex, cpp, parse, decl, types, conv, cval, stmt, init, regs, peep, out, target.c with each machine's facts, tfconv and bfconv shared with libc: ternary and IEEE floats); a back end per machine: trivm/ (expr, ops, assign, wide, frame, peep) and rv64/ (types, expr, ops, call, frame, float) |
| `tools/tfs.c`, `tfs8.c`, `tfscore.h`, `tfsck.h`, `tfsgrow.h`, `tfsboot.h`, `tfsexport.h` | host tool for disk images: mkfs, put/get, ls, cat, fsck, grow, kernel slots, upgrade, export (a tree out, for the base set); `mkfs8` and the binary TFS of riscv64 (tfs8.c) | tfscore.h (file system) and tfsck.h (checker) are shared with trinix's own /sbin/fsck (tools/fsck.c); compiled with `TFS8` they are the binary TFS (tfs8.c, /sbin/fsck on riscv64) |
| `os/boot/` | boot.c, the boot program every firmware shares; a firmware per machine: trivm/ (bios.c, start.tas), riscv64/ (bios.c, start.tas) | kernel slots A/B with checksums and a tries counter, the boot menu, struct bootinfo for the kernel (`<sys/boot.h>`) |
| `os/kernel/` | trinix kernel | see "The kernel" below |
| `os/modules/` | loadable kernel modules: hello, inet4 (IPv4); the machine's drivers in arch/trivm/: tnic (NIC driver) | linked in user space by insmod against /boot/kernel.map |
| `os/lib/` | libc (+ runtime of trc, Tryton runtime, libtnn) | the machine's part in arch/trivm/ (docs/ARCH.md step C1): sys.tas = system call stubs and setjmp, crt0.tas, rt.c/rt64.c/fp.c = trc helpers, math.c + fpu.tas = libm (riscv64: fpconv.c, fpu.tas, math*.c), string_s.tas and tlm_s.tas = hand-written kernels; tbytes.c = the byte view of tryte files; tnn.c = ternary NN; ty*.c = Tryton runtime |
| `os/include/` | headers of libc and trinix (`<trinix.h>`, `<tbytes.h>`, `<tnn.h>`, `<tryton.h>`) | the data model (limits, stdint, stddef, stdarg, float, setjmp) in arch/trivm/, chosen by the machine's macro; arch/null/ for the clang check |
| `os/bin/`, `os/sbin/` | userland: sh (multi-file), cc driver, ty (Tryton compiler), top, tdb (debugger), net tools, init, login, insmod... | |
| `os/tests/` | programs installed into trinix for the os suite | spin (preemption), fsstress, bigfile, scantest... |
| `os/etc/` | /etc defaults (rc, rc.net, profile, hosts, resolv.conf...); the services: rc.subr, rc.d/, defaults/rc.conf, rc.conf (docs/OS.md "Services") | install.sh keeps local edits of them (rc.conf too); rc.subr, rc.d and defaults/ are replaced |
| `os/install.sh`, `os/mkdisk.sh`, `os/gensrcmk.sh` | fill an image; make one; write /usr/src/Makefile for builds inside trinix | |
| `ports/` | third-party code: sbase, neatvi (vi), kilo, deco, pdpmake (make), gzip/zlib, bzip2, crypto (libtomcrypt, libtommath, curve25519 from dropbear), dropbear (ssh server, client, scp); tls is trinix's own TLS 1.3 client (with Mozilla's CA bundle) | each has Makefile.trinix and its licenses |
| `licenses/` | what of others' software the release files carry: `components` (one block each: license, text, where it goes), `check.py` (its one reader and checker, with the header scan), texts made from sources' headers, those of what the emulator's builds link in (musl, zig's compiler_rt, MinGW-w64, winpthreads); read by install.sh, the recipes, release/build.py and the site | licenses/README.md |
| `nn/` | host side of the NN work: training/conversion scripts, small models | `digits.tnn` is the test model; trilm/ converts TriLM |
| `man/` | the manual: manN/NAME.md, Markdown in the shape of man/man7/man.md; troff2md.py converts the ports' own troff pages at build time | installed in /usr/share/man, shown by os/bin/man.c through mdv; a top directory because the pages cover os/, tools/, ports/ and pkg/ alike, and docs/ is the contracts |
| `tests/` | all suites; `run-all.sh` runs them in parallel | see "Tests" |
| `docs/` | the contracts and the plan | |

### Layout rules

Where a new file goes, so the tree stays readable (README.md points
here):

- **One machine, one directory.** What is common sits at the top of a
  component; what belongs to one machine sits in a subdirectory named
  after the machine (`trivm/`, `rv64/`, later `aarch64/`). File names
  carry no machine prefix or suffix: `tools/trc/rv64/expr.c`, never
  `tools/trc/rv64_expr.c` or `expr_rv64.c`. Examples:
  `emulator/src/{trivm,rv64}/`, `tools/{tas,tld}/{trivm,rv64}.c`,
  `tools/trc/{trivm,rv64}/`, `os/kernel/arch/<machine>/`,
  `os/lib/arch/<machine>/`, `os/include/arch/<machine>/`,
  `os/boot/<machine>/`, `os/modules/arch/<machine>/`.
- **A program of several files is a directory** named after the
  program (`os/bin/sh/`, `os/bin/ty/`, `os/bin/more/`,
  `tools/{tas,tld,trc}/`); a one-file program is one file
  (`os/bin/ls.c`). Its headers live next to its sources.
- **Third-party code** is a directory under `ports/` with its license,
  `Makefile.trinix`, `TRINIX.md`, its check (`check.sh`, `check.out`)
  and, if it installs data, `install.trinix` (ports/README.md;
  docs/PORTING.md is the how-to, `make port-check PORT=NAME` its gate).
- **Tests: one suite, one directory** under `tests/`, named as the
  suite is named in tests/run-all.sh (suites of one area may share a
  parent: tests/rv64/{core,enc,cc,os,inet,ssh,self,boot,smp,threads,posix,jobs,pkg,sysupdate,utils}
  are the suites rv64, rv64enc, rv64cc, rv64os, rv64inet, rv64ssh,
  rv64self, rv64boot, rv64smp, rv64threads, rv64posix, rv64jobs, rv64pkg, rv64sysupdate and rv64utils), started by its `run.sh` (or `run.py`); its data
  files sit next to it; helpers shared by several suites go to
  `tests/lib/` (drive.py, autologin, sha512crypt.py).
- **Documents** are in `docs/`: a contract per subject (ISA.md,
  OS.md, NET.md, TOOLCHAIN.md, TRYTON*.md), plans (ARCH.md),
  logs (ARCH-LOG*.md); a port documents itself in its TRINIX.md.
- **A command comes with its manual page**, in the same commit:
  `man/man1/NAME.md` (section 8 for administration), written from the
  program's code in the shape of man/man7/man.md, with a STANDARDS
  section saying what of POSIX it does and leaves out; a new system
  call gets its section 2 page, a new file format its section 5 page,
  and a change of options or behaviour changes the page. A port with
  its own troff page names it as `NAME_MAN` in its Makefile.trinix,
  with trinix's part in PAGE.trinix.md beside it; a package ships its
  pages (docs/PKG.md). The suite man fails on a command in /bin, /sbin
  or /pkg/bin without a page, and on a page out of shape.
- **A port's license** goes with it: its block in licenses/components
  (name, authors from the sources' copyright lines, license as an SPDX
  expression, the path of its text, where it goes), its line in NOTICE
  and in tests/licenses/want, and for a package `file =
  share/licenses/NAME TEXT` and `link = share/licenses/NAME` in its
  recipe (licenses/README.md); a package of trinix's own ships LICENSE
  that way. A file with a notice its port's license file lacks (code
  taken from elsewhere) goes into a licenses/NAME.txt: the suite
  licenses scans the headers and fails on a copyright line that no
  component's text has. No GPL code in the base (a GPL program, like
  screen, only as a package, with `source = share/licenses/NAME.SOURCE`
  and its link in the recipe).
- **Object names** come from the path below the tool's own directory
  when basenames repeat (os/gensrcmk.sh: `trivm_expr.o`, `rv64_expr.o`);
  the host build mirrors the source tree under out/.
- Moving files: `git mv`, then the Makefile (`srcof` directories,
  source lists), os/gensrcmk.sh if a tool's sources move, this map, and
  the documents that cite the paths; `tests/arch/sameimage.sh` shows
  that the build did not change.

## The machine in two minutes

Read docs/ISA.md for the details.

- **Numbers.** A trit is −1/0/+1, a tryte 9 trits (−9841..9841), a word
  27 trits (±3.8·10¹²). Memory is addressed in trytes; a word is 3
  trytes, aligned. On the host a tryte is an int16 and a word an int64;
  on disk and in object files a word is 64 bits of BCT (2 bits a trit).
- **Registers.** r0 is zero; r1..r26; sp, fp, lr are r24..r26. r1 is the
  result register; arguments are on the stack.
- **Formats.** R, I (12-trit immediate), U (17-trit), B (branch), X
  (indexed: `LDWX rd, base, index, disp` = word at base + index·3 +
  disp).
- **One flag.** `nz` is the sign of the last result or comparison;
  branches take a 3-trit mask (lt/eq/gt).
- **Ternary instructions.** TMIN/TMAX/TMUL (tritwise and/or/xnor), TSUM,
  TDOT, TEXT/TINS (trit fields), SHL by trits. There are no binary
  and/or/xor instructions: C's `& | ^` go through helpers in rt.c, or
  constant forms inline.
- **Devices** are negative addresses (user mode may not touch them):
  console, disk (one 729-word sector a command), timer, RTC, IRQ
  controller, the NIC (−80..−87), harts (HARTID, NHARTS, IPI,
  HART_START), monitor hints. `CAS` is the atomic.
- **Paging.** 2187-tryte pages; a negative PTE is read-only.
- **Harts.** `trivm -c N` runs N harts as N host threads (trinix.sh uses
  4).

## The toolchain

docs/TOOLCHAIN.md is the contract. What you need to know to change it:

- **trc** computes every expression into r1 (an accumulator design),
  keeps hot locals in callee-saved registers (regs.c decides by a token
  prescan), then peep.c removes `OP r1; MOV rX, r1` pairs when r1 is
  dead. A cast that emits no code is see-through for those decisions.
  `p[i]` uses LDWX/STWX.
- **Evaluation order** of operands is unspecified in C and trc uses that
  (a pure right side may be computed first). Don't write code that
  relies on left-to-right order of `a + f()`.
- **Selfhost** compares the toolchain built inside trinix with the host
  build byte for byte, so the compiler must be deterministic.
- **Pragmas:** `#pragma trc byte_char` (char is 0..255) and
  `#pragma trc int32` (unsigned → int wraps as on 32-bit) for ported
  byte-oriented code.
- **Builtins:** `__tsum __tdot __tmul __tmin __tmax __tshl __text __tins`.
  Code that is not trivm-only calls them through `<tern.h>` (`t_sum`,
  `t_dot`, ... `t_ext`, `t_ins`): the builtins on trivm, exact C
  elsewhere. A bare builtin outside `#ifdef __trivm__` fails the arch
  check.
- **Known limits** are listed in TOOLCHAIN.md; a
  bug in trc gets a minimal test in tests/cc (differential against the
  host compiler).

## The kernel (os/kernel)

docs/OS.md is the contract. Files: main.c (boot, kprintf, kmem*), mem.c
(frames, page tables, uvm_*), proc.c (processes, scheduler, sleep and
wakeup, timer), trap.c (traps, system call dispatch), sysfile.c (file
system calls), sysproc.c (fcntl, sessions, set*id, chroot, nice
values), file.c (open files, pipes), fifo.c (named pipes, mknod),
flock.c (record locks, flock), fs.c (TFS: inodes, block trees, paths), fsdir.c (directory updates), bio.c (buffer
cache, the disk's flush), dev.c (devices, poll), tty.c (line discipline, console,
sessions), pty.c (pseudo-terminals), random.c (/dev/urandom), signal.c, sigctl.c (signal masks, sigsuspend, interval timers, sched_yield), mmap.c (mmap, munmap, mprotect), exec.c, procfs.c (/proc), bootinfo.c (what the BIOS handed over), core.c (core dumps), smp.c (harts,
the big lock, TLB shootdown), thread.c (threads, futexes), module.c
(insmod), net.c and net.h (network core), netdev.c (devices and loopback),
netio.c (data transfer), netlock.c (lock order and deferred wakeups),
fd.c (descriptor tables,
RLIMIT_NOFILE), ktab.c (tables that grow in chunks of frames: files,
inodes, pipes, sockets), sysctl.c (the sysctl table); klimits.h
declares those three. arch/trivm/ holds what only the ternary machine
has (docs/ARCH.md step B): entry.tas (kernel entry, trap entry and
exit, cas, wfi), mtrap.c (the trap frame: fork, exec and thread
frames, the signal frame and sigreturn, core registers, ESTAT),
pmap.c (the page tables: create, lookup, enter, remove; mem.c's uvm_*
use only these), binfmt.c (TRX executables, for exec.c), mdev.c (the
machine's lines in /proc/cpuinfo and /proc/meminfo) and machine.h (the device registers, exception and IRQ
numbers, page and stack sizes, the trap frame's `TF_*` slots, `WORD`,
and the `arch_*` accessors through which the generic kernel reaches
devices, trap registers, the page table base and the harts), which
kernel.h includes by the compiler's machine macro;
arch/null/machine.h stands in for the clang check. arch/riscv64/ is
the second machine, trivm's RV64 core (docs/ARCH-PORT.md "The RV64
port"); `make buildkernel buildworld TARGET=riscv64` builds its kernel,
libc and programs into out/riscv64 from the same lists (the machine's
part in os/kernel/arch/MACHINE/Makefile.inc and
os/lib/arch/MACHINE/Makefile.inc). Generic files never
write `MMIO()` or a literal word size. Physical addresses (frame number
times `PAGE`, `va2pa`, a page table's handle) become pointers only
through `P2V` (and back through `V2P`); `frames_alloc` returns a
pointer. Address spaces are walked with mem.c's `uvm_next` (which asks
pmap.c's `pmap_next`), never page by page up to `NPAGES`.

How it works, and what bites:

- **kprintf** is C's printf for the kernel's few conversions: `%d`
  and `%x` take an `int`, `%ld` and `%lx` a `long` (the same word on
  trivm, not elsewhere); the arch check (clang `-Werror=format`)
  rejects a mismatch.
- **Blocking = restart.** A call that cannot finish does `sleep_on(chan)`
  and returns; the TRAP instruction is re-executed when the process
  wakes. So a blocking system call must be idempotent up to the point it
  sleeps, or keep what it did in the thread and undo it where the wait
  can end otherwise (fifo.c's open: a record in struct proc, undone
  before a handler runs and when the thread leaves). `wakeup(chan)`
  wakes sleepers on chan and every poll() sleeper.
- **One big kernel lock (BKL).** Taken on kernel entry, dropped on exit
  (smp.c). The globals `cur`, `curtf`, `this_cpu`, `need_resched`,
  `blocked`, `restarted`, `irq_from_user`, `namei_err` belong to the
  lock holder. `BKL_HELD()` asserts guard frame_alloc, bread, iget,
  sleep_on and wakeup.
- **Unlocked windows.** Zeroing and copying whole pages runs with the
  lock let go (`unlocked_begin`/`unlocked_end`, `kzero_unlocked`,
  `kcopy_unlocked`), only where a call site declares with `UNLOCK_OK`
  that no static kernel buffer is in use (fork's copy, sbrk, stack
  growth on a user fault, exec's loading). Static buffers in the kernel
  (netio.c's Unix socket buffer, the ttys' buffers, procfs `tbuf`)
  assume the lock. Never let it go while one holds live data.
  Network interrupts, timers and Internet data transfers run with
  a configuration reader slot and the appropriate object locks.
  Their scratch buffers are per hart. See docs/OS.md "Network locks".
- **Threads** (OS.md "Threads"): a slot is a thread; what a process
  owns (page table, brk, files, cwd, signal handlers) is in its
  `struct tgroup` (`p->tg`, 0 for an ended zombie), and `pid` is the
  process id of every thread (`tid` the thread's). Find a process by
  `find_pid` (its leader). Removing user mappings needs
  `tlb_shootdown`. The unlocked windows are off while a process has
  more than one thread.
- **Adding a system call:** a number in trap.c (or sysfile.c), the stub
  in os/lib/arch/trivm/sys.tas, the prototype in a header, a line in
  OS.md's table. Socket calls all go through socketcall (64).
- **Modules:** `long mod_init(void)` / `long mod_exit(void)` (negative =
  refuse); call the kernel by name; big tables come from frames_alloc,
  not bss (insmod copies the whole image).
- **The network** is a family-agnostic core (devices, `lo`, ethertype
  dispatch, sockets) plus modules (tnic.ko, inet4.ko). Frames and
  socket data are bytes, `u8` (net.h), one a tryte on trivm. See
  docs/NET.md.
- **Disk format** (OS.md "Disk layout"): layout 3 (magic 1594325, names of up to 255):
  16 direct blocks, then single, double, triple indirect.

## Userland, libc and data

- **A char is a tryte.** Text is one code point per tryte. Byte data
  (network, gzip, files from the host via `tfs putb`) is one byte
  (0..255) per tryte.
- **EOF is −1 and so is a valid tryte.** Never use getc() for binary
  data; fread/fwrite check the stream's eof/err flags.
- **The byte view** (`<tbytes.h>`) maps any tryte to 1..4 bytes
  (UTF-8 for code points ≥ 0, 4-byte sequences for negatives) and back.
  gzip, bzip2, sha*sum, `tbytes`, `nc -T` and httpd/wget (`x-tbytes`)
  use it so tryte files survive byte-only channels.
- **cc** (os/bin/cc.c) runs trc → tas → tld with temporaries in
  /tmp/cc<pid>/ (parallel makes don't collide).
- **Ports** get `Makefile.trinix`; see ports/README.md.

## Tryton

docs/TRYTON.md is the contract. ty compiles `.ty` to C; the runtime is
os/lib/tyrt.c, tylib.c (+ more as it grows) and os/include/tryton.h.
Builtin modules (like `tnn`) are tables in os/bin/ty/mod.c with a pure
Python reference in tests/ty/ so the same program runs under CPython.
Any feature must keep "same output as CPython" true; what cannot is
rejected at compile time with a clear message (tests/ty/reject/).

## Neural networks

- libtnn (os/lib/tnn.c, `<tnn.h>`): ternary weights packed 27 to a word,
  activations split into trit planes, dense layers with TDOT, exact
  integer arithmetic. The host side (nn/) trains or converts and writes
  the model file.
- **Exactness is the test:** the host computes the same integers, and
  the suite compares logits, not just accuracy.
- Models that are not in git are downloaded and converted by a make
  target; their suites must pass (skip) without them.

## Tests

`make test` runs tests/run-all.sh: every suite in parallel (`TEST_JOBS=N
make test`: at most N at a time, for a small machine), logs in
out/test-logs/. Run one suite directly: `sh tests/os/run.sh`,
`sh tests/isa/run.sh`, `python3 -I tests/tty/run.py`, etc.

| suite | covers |
|---|---|
| tri | trit codec of the emulator |
| rv64csr | the RV64 core's CSRRS/CSRRC on mip: a device's SEIP is never latched into the software bits |
| isa | bare-metal programs: ALU, exceptions, FPU, timer, disk (and its flush: none asked of the host with nothing written), SMP, indexed loads |
| cc | trc against the host C compiler, program by program |
| tools | tas and tld refuse bad input with a message (no hang, crash or silently wrong object) and take good input, both targets (also in `make test-quick`) |
| arch | clang `-fsyntax-only` (riscv64 target, `__trinix__` without `__trivm__`) over every file trc compiles: kernel, modules, libc, programs, ports; kernel and module files also with `-Werror=format` (kprintf); the known errors are in tests/arch/clang-allow.txt (none in the kernel), a new one fails; skipped without clang (also in `make test-quick`, `make archcheck`) |
| tern | on the host, with the host's cc: `<tern.h>`'s C against a digit model, libtnn's digits logits, tlm_s.tas's C twins, crypt's `$6$` on emulated trits (tests/arch/tern.sh, also in `make test-quick`) |
| os | trinix end to end (session1.txt): files, pipes, faults, signals, ^C, users, persistence |
| sh | shell script behavior compared with dash, on trivm and riscv64 |
| self | the toolchain, libc and kernel rebuilt inside trinix, byte-identical |
| tty | through a real pty: status line, raw mode, top, kilo, vi, the console's ONLCR (off: a newline reaches the host as a bare LF), line editing |
| man | the manual: every page in the shape of man(7) (tests/man/shape.py), a page for every command on a new disk (commands.py), and man inside trinix on trivm and riscv64: by file, by NAME line, by section, a package's page, MANPATH, -k, -f, through a pipe and in the pager |
| licenses | licenses/check.py (the manifest's form and SPDX ids, every port has its block and NOTICE line, every text exists, packages ship theirs, the header scan) and the manifest against tests/licenses/want; planted notices the scan must find; a new disk of each machine has the base's texts in /usr/share/licenses and the default packages' in /pkg/share/licenses (screen's SOURCE note too); pkg install lua brings its text |
| fsck | fsck finds and repairs damage; tfs grow; the same on the binary TFS (tests/fsck/tfs8.sh, every damage of corrupt8.py) |
| boot | the BIOS: kernel slots, kinstall, checksum and tries fallback, boot menu, /proc/bootinfo, tfs upgrade |
| baseab | the base in trees /system/A and B paired with the kernel slots: install.sh --update switches kernel and base together; a failed update falls back to both |
| zip | gzip, bzip2, tar, sha256sum agree with the host |
| launcher | on the host, against a fake mirror over HTTPS: install.sh piped to sh, then `trinix update`: the newest already, the release line's order (rc.9 < rc.10 < the release < 0.1.10), an archive not matching SHA256SUMS and (with minisign) SHA256SUMS not signed refused, the disk and the old release untouched, an unpacked archive's launcher changes nothing; install.sh and trinix (install.ps1 and trinix.ps1) carry the same fetch-and-check text; with pwsh, or docker with mcr.microsoft.com/powershell already pulled, install.ps1 and trinix.ps1 parse and do the same (tests/launcher/ps.ps1), skipped otherwise |
| smp | 4 harts; the os and self suites at 4 harts |
| threads | pthreads at 4 harts: mutex, cond, barrier, futex, errno, malloc/stdio, fork, exit/exec/^C, guard page, TLB shootdown |
| posix | POSIX tier 1 at 4 harts (os/tests/posixtest.c): mmap/munmap/mprotect (anonymous, shared over fork and threads, files, no lost frames), signal masks, sigsuspend, setitimer, posix_spawn, ftw/nftw, wordexp, semaphores (threads, processes, named); then os/tests/masktest.c: the mask back after a handler, sigsuspend not ended by an ignored or a stop signal, SIG_IGN discarding a pending signal, pending signals over thread exit and exec; then os/tests/calltest.c: rename onto the same file and without write permission on the target directory, klog's append for root only, flock(), chroot, named pipes and mknod, nice values (a spinner at nice 19 among more spinners than harts gets far fewer ticks), sync and fsync; then os/tests/fifotest.c: the open of a named pipe (both orders, O_NONBLOCK, two readers, a writer come and gone, one that failed with EMFILE, EINTR, a killed and a stopped opener, racing pairs); then os/tests/libctest.c: strtol/strtoll's ERANGE, sem_open's new file where none can be planted, wordexp's WRDE_NOCMD inside `${ }`, posix_spawn from two threads, pututxline from racing processes, who over a crafted record file; the emulator's flushes of the disk in `$TRIVM_FLUSH_LOG` |
| jobs | job control at 2 harts: stop and continue in the kernel (os/tests/jobtest.c: waitpid's WUNTRACED/WCONTINUED, SIGCHLD, a stopped sleeper, orphaned groups, threads, forks while the group stops), then sh: ^Z, ps's T, jobs, bg, fg, kill and wait with %job, a background read (SIGTTIN), jobs in a pipeline and a subshell, fg in a subshell, `sh -m &`, ^\ while the shell reads |
| nn | the digits MLP, logits equal to the host's |
| net | the NIC and gateway, bare metal on trivm and riscv64 (one guest.c: ARP, ICMP, UDP, DNS, TCP, forwards, RX disarm, WFI woken by a frame, IRQ 4) |
| inet | the IPv4 stack in trinix: loopback, NIC, HTTP both ways, port forwards |
| ty | Tryton programs against CPython |
| crypto | the crypto port against known answers and the host |
| sqlite | the sqlite3 shell (ports/sqlite) in trinix against the host's sqlite3, byte for byte; the database file read back by the host (skipped without a host sqlite3) |
| ssh | the host's ssh and scp into trinix's dropbear: keys, passwords, a pty session |
| trilm | TriLM 99M in Tryton: tokens and logits equal CPython's (skipped without `make trilm`) |
| openai | nn/trilm/serve.ty, TriLM behind an OpenAI-compatible API in trinix, answers equal CPython's (skipped without `make trilm`) |
| tlz | tlz (pkg/src/tlz), lossless text compression with TriLM and an arithmetic coder: small texts pack and unpack in trinix and under CPython, the packed bytes identical (the tnn CDF in C against its Python twin), cross-unpack both ways, the sizes printed against gzip -9 and bzip2 -9 (skipped without `make trilm`) |
| rv64 | `trivm -m rv64`: our programs (host calls, devices, traps, S/U, Sv39, timer) and riscv-tests (fetched at a pinned revision; skipped offline) |
| rv64enc | tas --target=riscv64 against the official riscv-opcodes table (fetched at a pinned commit; skipped offline) |
| rv64cc | tests/cc and tests/rv64/cc built for riscv64 (trc, tas, tld); run with `trivm -m rv64` and compared with the host cc: floating point (fpops, fpsat), and, linked with libc, printf/strtod (fpio) and libm within 1 ulp (libm, ulpcmp.py) |
| rv64os | trinix for riscv64 (`make buildkernel buildworld TARGET=riscv64`) in `trivm -m rv64`: the banner, a binary TFS image (`tfs mkfs8`, `MACHINE=riscv64 os/mkdisk.sh`) read and written by the kernel, a session in sh, fsck at boot after a power loss and on a damaged disk (the same report as the host's tfs fsck) |
| rv64inet | IPv4 loopback, NIC, HTTP and port forwarding on riscv64 |
| rv64netlock | deferred socket wakeups, four-hart QEMU with TCP and UDP over two NICs on separate harts |
| rv64ssh | dropbear on riscv64 through the emulated NIC, with SSH and SCP |
| rv64smp | riscv64 on four harts started by the firmware through SBI: every hart runs user code, nproc says 4, rv64self (make -j4) passes on them |
| rv64threads | the threads suite on four riscv64 harts |
| rv64posix | the posix suite on four riscv64 harts |
| rv64jobs | the jobs suite on riscv64 |
| rv64trilm | TriLM 99M on riscv64 in Tryton: tokens and logits equal CPython's, the model in its byte form (BCT words) on the binary TFS, tokens per second on 1 and 4 harts (skipped without `make trilm`) |
| rv64tlz | tlz on riscv64: small texts pack and unpack there and under CPython (whose packed bytes suite tlz proves are trivm's), packed bytes identical, cross-unpack both ways (skipped without `make trilm`) |
| pkg | packages (docs/PKG.md): first pkg's bookkeeping under CPython (tests/pkg/host.sh: dependencies, link conflicts, release migration, the lock, gc); then in trinix the default ones on a new disk; update checks the signed index of the mock mirror.trinixos.com; install, run, remove; a tampered index refused; upgrade to a new revision |
| rv64pkg | the pkg suite on riscv64 |
| sysupdate | base updates from a mirror (docs/PKG.md "The base set"): a disk at X.Y.0, the mock mirror's X.Y.1 (pkg/mkbase.py from a second image); pkg update, sysupdate check and a login shell say it is there; sysupdate writes the idle tree and the kernel slot bound to it, and refuses a second one before the reboot; the reboot runs X.Y.1 (os-release, kernel.bootslot, kernel.basetree), an /etc edit, a /home file and an installed package stay, the tree written equals the image's file for file (`tfs export`); nothing newer is said so; a tampered base index and an older serial are refused; X.Y.2 whose kernel never starts falls back to X.Y.1 and its tree |
| rv64sysupdate | the sysupdate suite on riscv64 |
| utils | the POSIX utilities in trinix: awk, diff and patch (packages) and pr against the host's builds of the same sources, diff and patch both ways with the host's, stty -a/-g and setting modes (not -cs8, not a negative -g field), pr's bounds and -t -F, diff -N DIR FILE and a huge context, patch's refusal of `..` and absolute names, awk's math errors and POSIX classes, getconf, who after a login and after the session ended; tests/utils/calls.sh: grep -w and sed with \< and \>, mkfifo, mknod, flock, chroot, nice, renice, cron's month field |
| rv64utils | the utils suite on riscv64 |
| rv64self | riscv64 trinix rebuilds itself from /usr/src (`make toolchain libc kernel bin` with the generated Makefile): every result byte-identical to the host's build, then make install, the installed cc builds a program, and `make installkernel` puts the new kernel into slot B, which the firmware boots after a reboot |
| rv64boot | riscv64's firmware (os/boot/riscv64 around os/boot/boot.c) boots from kernel slot A or B of the binary TFS: kinstall and a confirmed trial boot, a damaged slot found by its checksum, the tries counter after a kernel that never comes up |

A new `arch` failure means C that only trc accepts (a missing
`#include`, a call before the declaration, trivm-only code outside
`#ifdef __trivm__`): fix the code. Add a line to
tests/arch/clang-allow.txt only for a known class with a planned fix
(the reason names the docs/ARCH.md step).

A refactor that should not change the build (docs/ARCH.md "same
image"): `sh tests/arch/sameimage.sh` builds HEAD and the working tree
side by side and lists every output that differs (not in `make test`).

Writing a test: make its own image under out/ (`sh os/mkdisk.sh IMG`,
`out/tfs put IMG tests/lib/autologin /etc/autologin`), drive input with
tests/lib/drive.py, match lines with the prompt stripped (`expect` in
tests/os/run.sh), keep the console on failure, register the suite in
tests/run-all.sh.

## Debugging recipes

- **A user program crashed:** trinix writes a core file and prints the
  pc with a symbol. `tdb core` inside trinix shows registers and a
  backtrace; `tdb core heap` and `find` look at memory.
- **Who writes this address?** `trivm -W ADDR` logs every user store to
  it (pc, lr, caller); `-V VALUE` logs stores of a value.
- **Where does the kernel spend time?** `trivm -K FILE` samples "hart pc
  lr" every 997 supervisor steps; map pcs with out/os/kernel.map
  (functions only: skip `.L` labels). `-P FILE` samples user mode.
- **A hung guest:** `kill -USR1` the emulator: it prints where every
  hart is (pc, lr or ra, sp, privilege) and goes on. A test that gives
  up does this itself before it kills the emulator (tests/lib/drive.py;
  `timeout -s USR1` in the self and smp suites), so the log of a hung
  suite has these lines; map the pcs with the kernel's map.
- **Kernel messages:** `dmesg`; a kernel panic prints a crash report with
  symbols when trivm gets `-s out/os/kernel.map` (trinix.sh does).
- **Disk state:** `out/tfs fsck IMG`, `out/tfs ls IMG /path`,
  `out/tfs cat IMG /path`, from the host, with the emulator stopped.
- **Instruction counts:** /proc/cpuinfo and the INSTRET registers;
  `cryptotest bench ALG N` shows the pattern for measuring code.
- **A failure only at 4 harts or under load:** treat it as a race;
  reproduce it with a loop inside trinix (many `make -j4` runs), not by
  re-running the suite until it is green.

## Pitfalls (each one happened)

- `make all` installs into your working disk image: don't.
- A stale kernel on a test image: after rebuilding the kernel, an
  existing image keeps the old one until `out/tfs kernel IMG
  out/kernel.trx` (mkdisk.sh does it for new images).
- `shutdown()` in libc is the socket call; powering off is `poweroff()`.
- macOS `sed -i ''` and GNU `sed -i` differ; scripts in the repo must
  work on both (or use python).
- On Linux/ARM `char` is unsigned: host code must not test `c < 0` to
  find UTF-8 bytes.
- Fixed sleeps in tests broke under load; drive by output instead.
- A backgrounded `sleep N; kill $(jobs -p)` did not kill load
  generators; use `timeout`.
- Network data are bytes: a raw tryte file sent through a socket loses
  everything outside 0..255 (use the byte view).
- A word store is three tryte stores to the other harts: data shared
  between threads that is not under a lock is read and written with
  `__cas` (a plain read is only a hint).
- The kernel image must fit the 243 blocks the disk reserves for it
  (tfs: "kernel larger than reserved area"): big tables go in frames
  at boot (the process table does), not in bss.
