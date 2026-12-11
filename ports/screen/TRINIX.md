# GNU screen on trinix

The terminal multiplexer: windows each running a program on a pty,
sessions that keep running detached and are attached again later.
Upstream: https://ftp.gnu.org/gnu/screen, version 4.9.1, GPL-3.0 or
later (COPYING). Not part of the base: a package (pkg/recipes/
screen.recipe, docs/PKG.md) that a new disk comes with, so its program
is /pkg/bin/screen; sessions live in ~/.screen (no SOCKDIR, no setuid:
one user's sessions only).

    screen                      # a new session; ^A ? lists the keys
    screen -dmS work sh         # a session that starts detached
    screen -ls                  # the sessions
    screen -r work              # attach; ^A d detaches again
    screen -S work -X stuff 'make\n'   # type into its window from outside
    screen -S work -X quit      # end it

## Configuration

`./configure` does not run on trinix: config.h is written by hand for
what the kernel and libc have. POSIX termios and job control, openpty,
AF_UNIX stream sockets, termcap (libc's, /etc/termcap). No utmp, no
multiuser sessions, no fd passing (see socket.c below).

The encodings differ by machine. On trivm a char is a code point (a
tryte), so ENCODINGS, UTF8 and DW_CHARS are off and screen moves
characters through untouched, as deco and vi do; its windows' pty
masters are put in character mode (TIOCSCHARS, pty.c OpenPTY), as a
master otherwise gives the slave's text as UTF-8 bytes (for dropbear),
which screen would pass on as characters of their own (U+00E2 and the
like: "â¢" for a bullet over ssh). On binary machines text is UTF-8
bytes and they are on, UTF-8 the default when no locale says otherwise
(screen.c: trinix sets no LANG); the tables for other encodings are in
the package, /pkg/share/screen/utf8encodings.

## Generated files

Upstream makes these at build time; here they are committed:

- term.h, kmapdef.c (term.sh over term.c) and tty.c (tty.sh): the same
  for every configuration.
- comm.h: the command numbers, from comm.c after the preprocessor, so
  they depend on config.h. It holds two lists, one for trivm and one
  for the binary machines, chosen by `__trivm__`. To make them again:

      cd ports/screen
      cc -E [-D__trivm__] -I. comm.c | sed -n \
          -e '/^ *{ "/y/abcdefghijklmnopqrstuvwxyz/ABCDEFGHIJKLMNOPQRSTUVWXYZ/' \
          -e '/^ *{ "/s/^ *{ "\([^"]*\)".*/\1/p' |
          awk '{ printf "#define RC_%s %d\n", $0, i++ } END { printf "\n#define RC_LAST %d\n", i - 1 }'

  and put each list in its half of comm.h. A list that does not match
  comm.c shifts every command after the difference to its neighbour.
- osdef.h: written by hand (trinix's headers declare everything).

The generated and hand-written files above (comm.h, config.h, osdef.h,
term.h, kmapdef.c, tty.c, Makefile.trinix) were added for trinix on
2026-11-28 and changed on 2026-11-29.

## Changes to upstream files

Marked with a `trinix:` comment or `__trinix__`, and each file with a
dated `trinix: modified for trinix` line under its license header (the
GPL's section 5(a)); the upstream files were taken unmodified on
2026-11-28:

- socket.c (2026-11-28, 2026-11-29): no sendmsg/recvmsg. Upstream passes the attaching
  terminal's descriptor with SCM_RIGHTS; here the message goes plainly
  and the server opens the terminal by its name (m_tty).
- socket.c (2026-11-29): bind and connect take `SUN_LEN(&a) + 1` as the address
  length instead of `strlen(path) + 2`, which assumes a 2-byte
  sa_family_t (trinix's is an int: the last character of the socket's
  name was lost).
- process.c (2026-11-29): w_FontE exists only with ENCODINGS; one use outside that
  #ifdef is fenced (upstream never builds FONT without ENCODINGS).
- window.c (2026-12-02): new windows erase with the current background
  colour (`defbce on`), as xterm and the host's terminal do. deco sets
  its panel colours and clears, and draws no blanks after that; with
  upstream's `defbce off` the panels came out black inside screen.
  `defbce off` in ~/.screenrc gives upstream's behaviour back.

## What the port brought to the system

- libc: `<locale.h>` (setlocale, localeconv for the one "C" locale),
  freopen, and index, rindex and bcmp in `<strings.h>`.
- trc: preprocessor directives inside a macro call's arguments (as gcc
  and clang take them; layer.c has #ifdef inside a long macro call),
  and `-D NAME=VALUE` read as a #define's body (a string value was the
  number 0 before, so screen's version said "(null)").

## Tested

tests/os and tests/rv64/os start a detached session, type into it with
`-X stuff`, check that the command ran, and end it with `-X quit`.
Attaching and detaching by hand (`screen -r`, `^A d`) works on both
machines.
