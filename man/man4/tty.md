# TTY(4)

## NAME

tty - terminals: the line discipline, and /dev/tty, the controlling terminal

## SYNOPSIS

    #include <termios.h>
    #include <sys/ioctl.h>

    /dev/tty            (major 8)

## DESCRIPTION

The console(4) and the pseudo-terminal slaves (pty(4)) are terminals,
and every one has the same line discipline between the programs and
the other side (the machine's console, or a pty master).

### Canonical mode

With ICANON (the default) typed characters are collected in a line
buffer and echoed (ECHO); the line is readable when it ends with a
newline. On the line:

- **Backspace** (VERASE, 127) erases a character, **^U** (VKILL) the
  line, **^W** (VWERASE) a word;
- **^D** (VEOF) hands over the line without a newline; at the start of
  a line a read then returns 0, the end of input;
- with ICRNL a carriage return is taken as a newline.

### Raw mode

Without ICANON characters go to the read queue as they come. A read
returns what is there, waiting for one character when there is none;
with VMIN 0 and VTIME 0 it does not wait, and with VMIN 0 and VTIME N
it waits at most N tenths of a second and then returns 0.

### Signals

With ISIG, **^C** (VINTR) sends SIGINT, **^\\** (VQUIT) SIGQUIT and
**^Z** (VSUSP) SIGTSTP to the terminal's foreground process group,
whoever typed it; the line typed so far is dropped. A change of the
window size sends SIGWINCH to that group.

### Background process groups

Job control (POSIX's general terminal interface): the processes of the
terminal's session that are not in its foreground group are in the
background, and the terminal keeps them from taking it over. For a
process whose controlling terminal it is:

- a **read** from a background group sends SIGTTIN to the group, which
  stops it until a shell continues it in the foreground (sh(1): `fg`);
- a **write** from a background group, when the TOSTOP mode is set
  (`stty tostop`), sends SIGTTOU to the group; without TOSTOP the
  output goes to the terminal;
- **setting the modes** (TCSETS, TCSETSW, TCSETSF: tcsetattr) or the
  foreground group (tcsetpgrp) from a background group sends SIGTTOU.

When the process stops, its call starts again from the beginning once
it continues. If the process catches the signal, the handler runs and
the call fails with EINTR. If it ignores or blocks SIGTTIN, a read
fails with EIO; if it ignores or blocks SIGTTOU, the write or the
setting goes on. A process in an orphaned process group (setpgid(2))
is not stopped: the call fails with EIO.

None of this applies to init's children (process group 1), nor to a
process in an orphaned group while the terminal's foreground group has
no members left (after the shell that set it has gone: a new login
shell takes the terminal). A group that is not orphaned, one with a
shell above it, is stopped (or gets EIO) even then.

### Output

With OPOST and ONLCR a newline is written as carriage return and
newline: on a pty by the kernel, on the console by the machine, which
the kernel tells (console(4)). With either off a newline is a bare line
feed.

### Sessions

Every process starts in session 0 with the console as its controlling
terminal. setsid(2) leaves it; a session leader that opens a pty slave
without O_NOCTTY, or uses TIOCSCTTY on one, takes it as its controlling
terminal. **/dev/tty** is the caller's controlling terminal (ENXIO
without one). The foreground process group belongs to the terminal and
is set with tcsetpgrp(2), only on the caller's own terminal and to a
group of the caller's session.

### ioctl requests

| request | what |
|---|---|
| TCGETS, TCSETS, TCSETSW, TCSETSF | get and set the termios modes (tcgetattr, tcsetattr; TCSETSF also drops the input) |
| TIOCGWINSZ, TIOCSWINSZ | the window size, struct winsize (rows, columns); setting it sends SIGWINCH |
| TIOCGPGRP, TIOCSPGRP | the foreground process group |
| TIOCSCTTY, TIOCNOTTY | take the terminal as the controlling one, or leave it |
| FIONREAD | how many characters can be read |

## FILES

- /dev/console: the console (console(4)).
- /dev/tty: the controlling terminal.
- /dev/pts/0 to /dev/pts/7: the pseudo-terminal slaves (pty(4)).

## STANDARDS

The termios flags and control characters have Linux's values and
layout (<termios.h>). Of POSIX's general terminal interface the line
discipline implements ICANON, ECHO, ISIG, ICRNL, OPOST, ONLCR and
TOSTOP, the characters VINTR, VQUIT, VSUSP, VERASE, VKILL, VWERASE and
VEOF, the background group checks of job control, and VTIME
with VMIN 0 (a VMIN above 1 is taken as 1); the other flags are kept
and reported but have no effect, and
there are no baud rates or parity (cfsetospeed and the like change
nothing). On trivm a terminal carries characters (code points), on
riscv64 UTF-8 bytes.

## SEE ALSO

console(4), pty(4), ioctl(2), setsid(2), setpgid(2), tcsetpgrp(2), stty(1), sh(1)
