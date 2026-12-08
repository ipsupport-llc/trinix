# CONSOLE(4)

## NAME

console - the machine's console

## SYNOPSIS

    /dev/console        (major 1, minor 0)

## DESCRIPTION

The console is the terminal of the machine itself: the emulator's
window or the terminal trivm runs in. The kernel writes its messages
there, init(8) starts the shell or login(8) on it, and every process
starts with it as its controlling terminal.

It has the line discipline of every terminal (tty(4)): canonical mode,
echo, ^C and the other control characters, raw mode. Characters go out
as they are; the machine writes a newline to the host's terminal as
carriage return and newline while OPOST and ONLCR are on (the default),
and as a bare line feed, which moves down a line in the same column,
when either is off (`stty -onlcr`, screen(1)). To a pipe or a file the
emulator writes the newline alone either way.

Its size is the emulator's: TIOCGWINSZ reads it, and when the window
changes size the foreground process group gets SIGWINCH. TIOCSWINSZ is
refused on the console.

On trivm the console carries characters: a code point in each tryte,
which the emulator turns into UTF-8 for the host's terminal and back.
On riscv64 it carries UTF-8 bytes.

## FILES

- /dev/console

## STANDARDS

POSIX has /dev/console without saying what it is. There are no virtual
consoles and no serial lines; ssh(1)'s sessions and screen(1)'s windows
are pseudo-terminals (pty(4)).

## SEE ALSO

tty(4), pty(4), init(8), login(8), dmesg(8)
