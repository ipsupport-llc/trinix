# Getting started

There are two ways in: a release, which runs at once, and the source,
which builds everything first. The rest of the handbook works with
either.

## From a release

One command installs the newest release and fetches its disk. On macOS
and Linux, in a terminal:

    curl -fsSL https://trinixos.com/install.sh | sh
    trinix                 # boots it: 4 harts, the network on

On Windows, in PowerShell:

    irm https://trinixos.com/install.ps1 | iex

then `trinix` in a new terminal. The installer picks the build for the
machine, checks it against the release's SHA256SUMS (and their
signature, where minisign is installed), puts it in `~/.trinix`
(`%LOCALAPPDATA%\trinix` on Windows) with `trinix` on the PATH
(`~/.local/bin`), and runs `trinix init`.

Later, `trinix update` installs a newer release of the emulator and
the launcher the same way, beside the old one: it says when there is
none, and refuses a download that does not check. Running the
installer again does the same. The disk and your files on it stay;
inside trinix, `sysupdate` updates the base system on the disk.

Or by hand: https://trinixos.com/download/ has the emulator for macOS,
Linux and Windows. Unpack it and, in its folder:

    ./trinix init          # fetches this release's disk and checks it
    ./trinix               # boots it: 4 harts, the network on

On Windows `trinix init` and `trinix` (trinix.cmd beside trivm.exe).
`trinix init --machine riscv64` and `trinix --machine riscv64` do the
same for the RISC-V machine (`-Machine riscv64` on Windows). The disk
stays between runs (`trinix where` says where); `trinix init --force`
starts over. `trinix help` lists the options: harts, port forwards
(`-N 2222:22`), no network. `trinix update` in such a folder only says
when there is a newer release (unpack its archive, or use the
installer).

Then go on at "Log in" below; skip what concerns building.

## From the source

### What you need

To build and run trinix: a C compiler, make, sh and python3 (the
default packages go onto the disk with pkg's own tools). To run the
test suites (`make test`) also openssl, `timeout`, and sqlite3 for
the sqlite suite.

**macOS** (Apple Silicon or Intel):

    xcode-select --install          # clang, make, git (the Command Line Tools)

That is enough to build and run. For the test suites, with Homebrew
(https://brew.sh):

    brew install python openssl

and, if `command -v timeout` finds nothing (older macOS has no
`timeout`), `brew install coreutils`. sqlite3 comes with macOS.

**Linux** (x86_64 or aarch64; tested on Debian with gcc 14):

    apt install build-essential git                  # to build and run
    apt install python3 openssl sqlite3              # for the test suites

The `arch` suite also uses clang when there is one and is skipped
otherwise.

### Build and boot

From the top of the repository:

    ./trinix.sh

The first run builds the emulator, the toolchain, the kernel and every
program, makes a disk image, out/disk-trivm.img, installs the system
into it and boots. That takes a while, and trinix.sh says so; with
`--verbose` it shows every compile, link and install step as it goes. Later runs rebuild only what changed, copy it into
the image and boot; your own files in the image stay.

The firmware comes first:

    trivm bios 3.0
      memory 129140163 trytes, 4 harts
      ...
      slot A: good, gen 1, #368 337e6f2, 150764 words (active)
      Esc: boot menu

then the kernel's messages, the services, and a login prompt.

## Log in

Two accounts exist on a new disk, both without a password:

- `root`, the administrator;
- `user`, an ordinary user with its home in /home/user.

Give one a password with `passwd` (as root: `passwd user`) before you
open the machine to the network (chapter 6). New users: `adduser NAME`.

After logging in, read the greeting:

    cat /usr/share/doc/welcome

It lists things to try, from the language model to the compiler.

## Leave

- `shutdown` (or `poweroff`, `halt`) powers the machine off cleanly;
  `reboot` restarts it.
- Ctrl-] leaves the emulator at once, like pulling the plug. The next
  boot finds the disk not clean and runs fsck before it goes on
  (chapter 9).

## trinix.sh

    ./trinix.sh                  # build what changed, boot
    ./trinix.sh --fresh          # start over with a new disk image
    ./trinix.sh --disk 59049     # a bigger disk (blocks of 2187 trytes); the files stay
    ./trinix.sh --cpus 1         # one hart (4 by default; $TRIVM_CPUS too)
    ./trinix.sh --nonet          # without the network card
    ./trinix.sh -N 2222:22       # forward 127.0.0.1:2222 on the host to port 22 inside
    ./trinix.sh --single         # boot single-user: a root shell, no services
    ./trinix.sh --verbose        # show every build step (also -v, --v)
    ./trinix.sh --arch riscv64   # another machine (chapter 10)

Each machine has its own image, out/disk-MACHINE.img. When a change of
the disk layout makes an old image unusable, trinix.sh keeps it as
out/disk-MACHINE.img.old and makes a new one; it says so when it does.

## Other ways in

`make help` lists the make targets. `make test` runs every test suite
(a few minutes); the developer's side is in CONTRIBUTING.md.
