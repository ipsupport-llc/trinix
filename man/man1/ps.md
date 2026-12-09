# PS(1)

## NAME

ps - list the processes

## SYNOPSIS

    ps

## DESCRIPTION

**ps** prints a line for each process of the system, every user's,
sorted by process id, under the header

      PID  PPID  UID STATE   PAGES COMMAND

- **PID**, **PPID**: the process and its parent.
- **UID**: the user id.
- **STATE**: `R` running or ready to run, `S` sleeping (waiting for
  something), `T` stopped (by ^Z or a stop signal, until a SIGCONT;
  kill(2)), `Z` a zombie: ended, its status not yet collected by its
  parent with wait(2).
- **PAGES**: the pages of memory the process has (2187 trytes each on
  trivm, 4096 bytes on riscv64).
- **COMMAND**: the command line it was started with.

The information comes from /proc: the directory of each process holds
`status` and `cmdline`. A process that ends while ps reads is left
out. Arguments are ignored.

## EXIT STATUS

0, or 1 when /proc cannot be read.

## FILES

- `/proc/PID/status`: PPid, Uid, State and VmPages of a process.
- `/proc/PID/cmdline`: its command line.

## EXAMPLES

    ps
    ps | grep httpd

## STANDARDS

POSIX's ps shows only the caller's processes by default and has the
options -A, -e, -f, -l, -o, -p, -t, -u and others; this ps always
lists every process, has no options and shows one fixed set of
columns. There is no CPU time column: top(1) shows it.

## SEE ALSO

top(1), kill(1), uptime(1), fork(2), wait(2)
