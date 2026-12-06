# Machines

trinix runs on more than one machine, built from the same sources by
the same compiler with a back end per machine. The machines come in two
kinds: ternary, the reason trinix exists, and binary, the computers
everyone has. Pick one with `--arch`:

    ./trinix.sh                       # trivm (the default)
    ./trinix.sh --arch riscv64        # (or --arch rv64)

Each machine has its own disk image, out/disk-MACHINE.img, and its own
firmware, which boots the kernel from slot A or B of that disk
(chapter 9).

| machine | kind | the emulated hardware | text | harts | network | neural networks |
|---|---|---|---|---|---|---|
| trivm | ternary | trivm's balanced-ternary RISC machine: 27-trit words, 9-trit trytes, TDOT (docs/ISA.md) | a code point per `char` | up to 8 | yes | yes |
| riscv64 | binary | trivm's RISC-V core: RV64G, Sv39 (docs/ISA-RV64.md) | UTF-8 | up to 8 | yes | yes, emulated (slow) |

## What every machine has

The kernel, the shell and the commands, services, users, TFS with its
fsck, kernel slots and base trees with updates and fallback, the C
compiler and make, Tryton, sqlite3, deco and vi, Unix-domain sockets,
and the sources in /usr/src from which `make world` rebuilds the system
on the machine itself, byte for byte the same as the host's build.

## Ternary machines

### trivm

The machine trinix was made for. A character is a tryte and text is one
Unicode code point per `char`; sizes count trytes (`sizeof(int)` is 3);
floating point is ternary. TDOT runs ternary neural networks (chapter
8). It has up to 8 harts, the network card, and loadable kernel modules
(the IPv4 stack is one). Disk blocks are 2187 trytes; programs are TRX
files.

## Binary machines

What the binary machines share: a byte is a `char` and text is UTF-8,
as on the host (the shell's line editor and the terminal erase whole
characters); IEEE 754 floating point; LP64 (`int` 4 bytes, `long` and
pointers 8); disk blocks of 4096 bytes; programs are static ELF64
files. The ternary builtins exist as portable C (`<tern.h>`).

### riscv64

trivm's RISC-V core: RV64G with Sv39 paging, run by `trivm -m rv64`.
Its firmware stays in memory and starts the other harts for the kernel
through SBI, as OpenSBI does on a RISC-V board, so `./trinix.sh --arch
riscv64` runs on 4 harts like trivm. IPv4 and the NIC's driver are
loadable kernel modules, as on trivm (`lsmod`, `insmod`, `rmmod`).
Port forwarding works with `./trinix.sh --arch riscv64 -N 2222:22`
once dropbear is enabled. The neural networks run there too: the
models are installed in their byte form and libtnn emulates TDOT
exactly, far more slowly (chapter 8; the suites rv64trilm and rv64tlz).

## Another machine

A new machine brings a back end for the compiler, the kernel's and
libc's machine directories, and a firmware around the shared boot
program; docs/ARCH-PORT.md tells how riscv64 was done and what the rule
for every port is.
