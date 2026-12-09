# SYSCTL(8)

## NAME

sysctl - show and set kernel settings

## SYNOPSIS

    sysctl [-n] [-a]
    sysctl [-n] NAME[=VALUE]...

## DESCRIPTION

The kernel's settings and figures are files under /proc/sys: the name
`net.core.somaxconn` is the file /proc/sys/net/core/somaxconn, the
dots standing for slashes. **sysctl** reads and writes them by name.

For each NAME it prints `NAME = VALUE`; for each `NAME=VALUE` it sets
the value and then prints it as for NAME. Without a NAME, and with -a,
it prints every setting, group by group. Only root may set a value,
and only the writable ones; a number out of its range is refused.

Some of the settings:

| name | what |
|---|---|
| `kernel.hostname` | the host name, set from /etc/hostname at boot |
| `kernel.core_dumps` | 0 turns core dumps off |
| `kernel.core_pattern` | the core file's name: `%p` pid, `%e` program, `%u` uid |
| `kernel.printk_console` | 0 keeps kernel messages off the console |
| `kernel.maxfiles` | open files in the system at most |
| `fs.nr_open` | the highest a hard RLIMIT\_NOFILE may be |
| `net.core.somaxconn` | the longest listen backlog |
| `net.inet4.ip.forwarding` | 1 forwards IPv4 packets between interfaces (0 by default) |
| `net.inet4.tcp.max_conns` | TCP connections at most |
| `kernel.runlevel` | init's runlevel (runlevel(8)) |
| `kernel.bootslot` | the kernel slot booted: A, B, or - |
| `kernel.basetree` | the base tree in use: A or B |
| `kernel.heartbeat` | VisionFive 2 heartbeat LED (0 off, 1 on by default, when described by the device tree) |
| `kernel.watchdog` | VisionFive 2 running watchdog (1 by default: started at the first timer tick, reloaded every second, a reset after some two minutes without a tick; 0 stops it) |
| `kernel.panic` | seconds after a panic before the machine reboots; 0 stops (10 on a board, 0 in the emulator) |
| `kernel.ctrlaltdel` | 1 (default): Ctrl-Alt-Del on a USB keyboard reboots in order, as `reboot`; 0: the keys go to the terminal as ESC [ 3 ; 7 ~ |
| `kernel.irq.console`, `.net0`, `.net1`, `.disk`, `.usb` | the hart that takes each device's interrupts on a board with a PLIC (defaults 0, 1, 2, 3, 3; until a hart is up, hart 0 takes its share); writing moves it at once. `/proc/interrupts` counts them per hart and, under the counts, shows each hart's PLIC context (CTX), its priority threshold (THR, 0 lets every source through), the polls that found an external interrupt pending (SEI) and the claims that gave nothing (EMP). Elsewhere (trivm, QEMU's own port) hart 0 takes them all and a write fails with ENODEV |
| `kernel.bootok` | 1 once init has confirmed a good start |
| `hw.temperature` | the VisionFive 2's SoC temperature in thousandths of a degree Celsius, read every 250 ms (`-` where there is no sensor) |
| `hw.cpu_mhz`, `hw.throttle` | the CPU clock now, and how many times the kernel has halved it for heat (0: none) |
| `hw.temp_passive` | from this temperature (85000 by default) the CPU clock halves once a second, down to a quarter; 2 degrees below it, it doubles back once every 5 s |
| `hw.temp_critical` | at this temperature (100000 by default) the system powers off in order, as the power button does |

Read-only figures include `kernel.ostype`, `kernel.osrelease`,
`kernel.version`, `kernel.bootargs`, `kernel.openfiles`,
`kernel.image_end` (where the running kernel's image ends: insmod(8)
checks a kernel map against it), `vm.free_pages` and `fs.free_blocks`. The full list, with ranges, is
in /usr/share/doc/reference/OS.md, "Kernel log, sysctl, statfs".
Every change is noted in the kernel log (dmesg(8)). The command
prints one success line on standard output, for example
`kernel.heartbeat = 0`. Diagnostics go to standard error with the
`sysctl:` prefix.

## OPTIONS

- **-a**, **-A**: print every setting.
- **-n**: print values only, without `NAME = `, for what follows on
  the command line (put it first).
- **-w**: accepted and ignored: `NAME=VALUE` sets a value without it.

## EXIT STATUS

0 on success, 1 when a name does not exist or a value cannot be set,
2 for an unknown option.

## FILES

- `/proc/sys`: the settings, one file each.

## EXAMPLES

    sysctl -a
    sysctl kernel.bootslot kernel.basetree
    sysctl -n kernel.hostname
    sysctl net.core.somaxconn=256

## STANDARDS

Not in POSIX. The names and their /proc/sys files are trinix's own,
read through files rather than a sysctl system call. A setting does
not survive a reboot; to set one at every boot, put the sysctl
command in /etc/rc.local (rc(8)).

## SEE ALSO

dmesg(8), runlevel(8), init(8), hostname(1), rc(8)
