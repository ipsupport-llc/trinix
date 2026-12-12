# Porting a program to trinix

How a third-party C program becomes a port: where its files go, how it
is built for every machine, what trinix lacks and how ports work around
it, how it is checked, and how to send it. CONTRIBUTING.md's rules are
binding; ports/README.md lists the ports and what text means on trivm.
`make port-check PORT=NAME` is the gate a port passes before review.

## What a port is

A directory `ports/NAME/` with:

| file | what |
|---|---|
| upstream's sources | the files the build needs, as upstream ships them, plus its license file |
| `Makefile.trinix` | `NAME_PROGS` (each built from `PROG.c`), `NAME_LIBSRC` (the other sources, linked from `libport.a`), `NAME_MAN` (upstream's troff pages, if any) |
| `TRINIX.md` | upstream, version, license; every change and why; what does not work; how it is checked |
| `check.sh`, `check.out` | the port's own check in trinix (below) |
| `PAGE.trinix.md` | trinix's part of each troff page in `NAME_MAN`, beside it |
| `install.trinix` | only if the port installs data files besides its programs |

and outside it:

- `pkg/recipes/NAME.recipe`: the package (docs/PKG.md). A new port is
  a package unless the maintainers decide it belongs in the base.
- `licenses/components`: its block (name, authors from the sources'
  copyright lines, an SPDX expression, the path of its text); its line
  in NOTICE and in tests/licenses/want (licenses/README.md).
- `man/manN/NAME.md`, when upstream has no troff page: written from
  the program's code in the shape of man/man7/man.md.
- ports/README.md: its row in the table.

The Makefile finds a port by its `Makefile.trinix`; nothing else needs
to name it. Its programs land in `out/os/ports/NAME/` (trivm, `.trx`)
and `out/MACHINE/ports/NAME/` (riscv64, x86_64, `.elf`).

## Step by step

1. **Choose the version and check the license.** A release tag or a
   commit of upstream, written in TRINIX.md. Permissive licenses go
   anywhere; GPL code only as a package, never in the base (its recipe
   carries a `source =` line, docs/PKG.md). Note the license of every
   file you take: a file with a notice the main license file lacks
   needs its own text (licenses/README.md).
2. **First commit: upstream, unmodified.** Only the files the build
   needs, as upstream has them, and its license. Everything trinix
   changes comes in later commits, so `git diff` against the first
   shows exactly what the port did.
3. **Makefile.trinix**, then build for each machine:

       make toolchain
       make buildworld                    # trivm
       make buildworld TARGET=riscv64
       make buildworld TARGET=x86_64

   trc is the compiler on every machine (docs/TOOLCHAIN.md): C11
   without VLAs' corners, no inline assembly of other compilers, no GNU
   extensions beyond the common ones. A diagnostic of trc about valid C
   is a bug in trc: report it with the smallest file that shows it,
   and work around it under `#ifdef __TRC__` meanwhile.
4. **Make it build, changing as little as possible.** Each change goes
   under the narrowest macro that is true, and TRINIX.md lists it:
   - `__trivm__`: only the ternary machine needs it (trytes, a `char`
     holding a code point, trit arithmetic);
   - `__trinix__`: any trinix needs it (a missing call, a different
     path, a feature the OS lacks);
   - `__TRC__`: a limit of the compiler.

   What libc lacks that the port needs: a POSIX or common call that
   other programs will want goes into libc (os/lib, with its manual
   page in section 2 or 3, a commit of its own, a test). Something only
   this program needs goes into the port's own `compat.c` (ports/patch
   and ports/awk have examples). Prefer the first.
5. **Text and bytes on trivm** (ports/README.md, "Text on trivm"):
   files and the console carry characters, sockets carry bytes, byte
   data goes through `<tbytes.h>`, a pseudo-terminal's master wants
   `TIOCSCHARS` when the other end is trinix's own terminal. Run the
   program on trivm with non-ASCII text before you call it done.
6. **TRINIX.md**: upstream URL, version, license; the list of changes
   (file: what, why); what is left out or does not work; how the check
   covers it. Read a few existing ones (ports/patch, ports/iperf3,
   ports/doas) for the tone: plain, short, specific.
7. **The manual**: every command in /bin, /sbin or /pkg/bin has a page
   (the suite man fails otherwise). Upstream's troff page: name it in
   `NAME_MAN` and put trinix's part in `PAGE.trinix.md` beside it. No
   page upstream: write `man/man1/NAME.md` from the code, with a
   STANDARDS section.
8. **The licenses**: the block in licenses/components, the NOTICE line,
   tests/licenses/want, and in the recipe
   `file = share/licenses/NAME TEXT` and `link = share/licenses/NAME`.
   `python3 -I licenses/check.py` says what is missing.
9. **The package**: pkg/recipes/NAME.recipe, `machines = trivm riscv64
   x86_64` unless one cannot run it (say why in TRINIX.md); a `file`
   and a `link` line for each program, page and license. `make mirror`
   builds it.
10. **The check** (below), then `make port-check PORT=NAME`.
11. Add the port's row to ports/README.md and send it.

## The check

Each port proves itself in trinix with `ports/NAME/check.sh`, a sh
script, and `ports/NAME/check.out`, what it prints. The suites ports
(trivm) and rv64ports (riscv64) boot a fresh trinix, put the port's
programs in `/root/port/NAME/bin` ahead of the rest of `PATH`, copy the
files of `ports/NAME/check.d/` (if there is one) into the directory the
script starts in (a `.bytes` fixture is copied byte for byte and loses
the suffix), run it, and require its output (stdout and stderr
together) to be `check.out` byte for byte and its exit status 0. Where
one machine rightly prints something else (the length of a string in
characters and in bytes), `check.MACHINE.out` takes its place there.

A good check is short (seconds, not minutes), uses the program as a
user would (a file in, a file out, a pipe, an option or two), includes
non-ASCII text, and shows an error path (a bad input refused, an exit
status). It does not need the network or a terminal; an interactive
program shows what it can without one (`--version`, a batch mode).
ports/lua, ports/gzip and ports/bzip2 have examples. Write `check.out`
from what the program must print, not by copying what it printed:
the check is worth what that comparison is.

    sh tests/ports/run.sh trivm NAME      # one port, one machine
    sh tests/ports/run.sh riscv64 NAME
    make port-check PORT=NAME             # all of it

`make port-check` builds the kernel and the world for trivm, riscv64
and x86_64, runs the license and manual checks, and the port's check on
trivm and riscv64. It is what review starts from; `make test` (every
suite) runs in CI.

## What trinix does not have (yet)

Things ports have met, and what they did:

- **No `<stdatomic.h>`, no `_Thread_local`.** Threads work
  (`<pthread.h>`), atomics do not: iperf3 counts under a mutex.
- **No curses.** `<termcap.h>` and `<termios.h>` are there; screen,
  neatvi and kilo draw with termcap or plain escape sequences.
- **No shared libraries, no `dlopen`.** Everything links statically;
  a plugin system becomes a fixed list.
- **No IPv6** yet; `getaddrinfo` returns IPv4.
- **No `<sys/queue.h>`**: ports/patch carries its own small copy;
  check os/include before copying one in, and move a header into libc
  when a second port needs it.

When a port needs one of these, say so in its TRINIX.md and in the
pull request: a missing piece of the OS is often worth doing for its
own sake.

## Sending a port

One port, one pull request, from a branch named `port/NAME`:

- the first commit upstream's files unmodified, then trinix's changes
  in commits that say what and why (CONTRIBUTING.md: English, plain);
- the pull request says what the program is, the version, the license,
  what was changed, what does not work, and pastes the last lines of
  `make port-check PORT=NAME`;
- CI runs `make test`; a maintainer reviews the port against this
  document.

trinix is developed in a separate tree, and each release is one commit
here. An accepted pull request is therefore applied by a maintainer to
the development tree, with you as its author or co-author; it reaches
this repository with the next release, and the pull request is closed
with a link to it.

### Ideas

Programs people have asked for, each a reasonable first port: bc
(Gavin Howard's), jq, mg (OpenBSD's micro Emacs), xz (liblzma and the
command), zstd, units, file (libmagic), nnn, a Forth. A port that
needs something from the list above is a bigger job: say so first in
an issue.
