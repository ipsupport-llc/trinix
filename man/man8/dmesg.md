# DMESG(8)

## NAME

dmesg - print or clear the kernel log

## SYNOPSIS

    dmesg [-c | -C]

## DESCRIPTION

**dmesg** prints the kernel log: everything the kernel has printed
since it started (the boot messages, crashes and core dumps, sysctl
changes) as far as the log still holds it, each line stamped with the
uptime. The log is a ring of the last 13122 characters; older lines
are lost as new ones come. dmesg reads it from /proc/kmsg.

Records that root's programs send to the system log while syslogd(8)
is not running go into the kernel log too, so dmesg shows them.

## OPTIONS

- **-c**: print the log, then clear it.
- **-C**: clear the log without printing it.

Clearing needs root.

## EXIT STATUS

0 on success, 1 when the log cannot be read or cleared, 2 for a wrong
command line.

## FILES

- `/proc/kmsg`: the kernel log.

## EXAMPLES

    dmesg | tail
    dmesg | grep slot      # which kernel slot booted, and fallbacks
    dmesg -c > /tmp/boot.log

## STANDARDS

Not in POSIX. The log is trinix's own (system call 58, klog); there
are no log levels to filter by, no follow mode and no options other
than -c and -C. /usr/share/doc/reference/OS.md, "Kernel log, sysctl,
statfs", describes it.

## SEE ALSO

syslogd(8), sysctl(8), init(8)
