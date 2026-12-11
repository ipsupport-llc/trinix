# TTYS(5)

## NAME

ttys - the terminals init starts a login on

## SYNOPSIS

    /etc/ttys
    /etc/defaults/ttys

## DESCRIPTION

In multi-user mode init(8) starts a session on each terminal this file
names "on", and starts it again when it ends. init reads /etc/ttys; on
a system without one it reads /etc/defaults/ttys, which an install
replaces (copy it to /etc/ttys to change it). With neither, the
console alone gets a login.

A line is four fields, separated by blanks; `#` starts a comment:

    name    command        type    status

- **name**: the terminal, a file in /dev: `console`, or a screen
  terminal `ttyv0` to `ttyv3` (vt(4)).
- **command**: what runs there, in double quotes when it has blanks;
  usually `/sbin/login`.
- **type**: TERM for the session (termcap(5)); `xterm` for the console
  and the screen.
- **status**: `on`, or `off` for a line init leaves alone.

The console's session is init's own; any other terminal gets a session
of its own with the terminal as its controlling terminal. A screen
terminal on a machine without a screen is skipped.

## FILES

/etc/defaults/ttys: the console and ttyv0 to ttyv3, all on.

## EXAMPLES

No login on the fourth screen terminal: copy /etc/defaults/ttys to
/etc/ttys and change its last line to

    ttyv3     /sbin/login      xterm   off

then reboot, or `init 1` and `init 3`, for init to read it again.

## SEE ALSO

init(8), login(8), vt(4), termcap(5)
