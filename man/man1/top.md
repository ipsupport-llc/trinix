# TOP(1)

## NAME

top, htop - show the processes and the load, refreshed

## SYNOPSIS

    top
    htop

## DESCRIPTION

**top** fills the terminal's alternate screen with a view in the style
of htop and draws it again every 1.5 seconds, or at once after a key.
**htop** is the same program. Quitting gives the screen back as it
was.

At the top on the left, a bar for each hart (up to eight): the part of
the last interval it ran user code in green, kernel code in red, and
the percentage; then a bar for memory (used of total) and one for the
disk of / (used of total). On the right: the number of tasks and how
many of them can run, the load averages over 1, 5 and 15 minutes, the
time since boot and the number of harts.

Below, a line for each process, sorted by CPU use (the most first):

- **PID**, **USER** (from /etc/passwd), **S** (the state: R running or
  ready, in green; S sleeping; T stopped; Z zombie);
- **CPU%**: its share of one hart over the last interval;
- **MEM%** and **RES kT**: its memory, as a share of all memory and in
  thousands of trytes;
- **TIME+**: the CPU time it has used, minutes:seconds.hundredths;
- **Command**: its command line, or its name in brackets when it has
  none; root's in bold.

A selection bar marks one process, for the kill keys. The list shows
as many processes as the window has room for; it does not scroll.

When standard input is not a terminal, top draws two frames a second
apart and exits.

## KEYS

- **Up**, **Down**, **k**, **j**: move the selection.
- **P**, **M**, **T**: sort by CPU, by memory, by CPU time.
- **F6**, **s**: the next of the three sort orders.
- **F9**, **K**: send SIGTERM to the selected process; the same key
  again, with nothing between, sends SIGKILL.
- **F10**, **q**, **Ctrl-C**: quit.

The bottom line shows the function keys and the sort order.

## EXIT STATUS

0.

## FILES

- `/proc/stat`: the busy and idle ticks of each hart, user and kernel
  apart.
- `/proc/meminfo`, `/proc/loadavg`, `/proc/uptime`: memory, load and
  time since boot.
- `/proc/PID/status`, `/proc/PID/cmdline`: a process's user and
  command line.

## STANDARDS

Not in POSIX. Neither the classic top nor htop: no options (no delay,
no batch mode, no count), no tree view, no filtering, no renice, no
configuration. The memory figures are written for trivm, labeled in
trytes with a page of 2187 trytes. On riscv64 the Mem and Dsk bars are
in bytes though labeled T, and RES and MEM% count a 4096-byte page as
2187, so they read low.

## SEE ALSO

ps(1), uptime(1), nproc(1), kill(1), df(1)
