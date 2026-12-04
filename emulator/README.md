# The emulator: trivm

One program, two machines:

- a **balanced-ternary RISC machine**: trits of −1, 0 and +1, 9-trit
  trytes, 27-trit words, a ternary FPU, paging, up to 27 harts
  (docs/ISA.md);
- a **64-bit RISC-V machine** (RV64G, Sv39, a CLINT, up to 8 harts;
  docs/ISA-RV64.md).

Both have a console, a disk, a timer, an entropy source and a network
card behind a user-mode gateway (the guest reaches the host's network
with no privileges). Each hart is a host thread.

## Layout

- `src/main.c` picks the machine; `src/trivm/` is the ternary machine
  (cpu.c, dev.c, fpu.c, mon.c the status line), `src/rv64/` the RISC-V
  one, `src/slirp/` the network gateway both use, `src/disk.c` the
  disk image both open, flush (the disk's command 0, power-off, reboot,
  exit) and close.
- `src/host.h` is everything the emulator asks of the host OS (console,
  waiting, sockets, time, entropy): `src/host/posix.c` for macOS and
  Linux, `src/host/win32.c` for Windows, with `win32.manifest` (UTF-8 as
  the process code page). Nothing else includes system headers for
  those.
- `launcher/`: what a release archive gives people besides the
  emulator and the firmware: `trinix` (POSIX sh, macOS and Linux),
  `trinix.ps1` and `trinix.cmd` (Windows), which fetch a release's disk
  image, check it and boot it from a data directory of their own, and
  README.md, the archive's first page.
- `tests/test_tri.c`: the trit codec (suite `tri`). The machines' own
  suites are tests/isa (ternary programs) and tests/rv64 (the RISC-V
  core and riscv-tests).

## Build and run

From the top of the repository:

    make out/trivm                              # macOS or Linux
    make emulator-windows LLVM_MINGW=/path/to/llvm-mingw
                                                # Windows 10+: out/windows/{x86_64,aarch64}/trivm.exe

    out/trivm [options] image.trx               # the ternary machine
    out/trivm -m rv64 [options] prog.elf        # the RISC-V machine

`out/trivm` alone lists the options: harts (`-c`), a disk (`-d`), the
network card (`-n`), port forwards (`-N host:guest`), tracing and
profiling. Ctrl-] leaves the emulator; `kill -USR1` prints where every
hart is and, with `-n`, writes the network gateway's state to
`$TMPDIR/trivm-PID-net.txt` (each TCP connection: what the host sent
that the guest has not acknowledged, the guest's window, the
retransmission count), for a download that stalls. trinix.sh at the top builds the OS and boots it.

From a release archive (trivm, firmware/, the launcher and VERSION side
by side): `./trinix init` once, which fetches that release's disk from
the mirror and checks it (or `--from FILE|URL`), then `./trinix`
(`--machine riscv64`, `--cpus N`, `--nonet`, `-N 2222:22`). On Windows
the same with `trinix.cmd` and PowerShell-style options (`-Machine`,
`-Cpus`, `-NoNet`, `-Forward`). `trinix help` has the rest.
