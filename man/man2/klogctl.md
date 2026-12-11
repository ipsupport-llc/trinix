# KLOGCTL(2)

## NAME

klogctl - clear the kernel log or add a line to it

## SYNOPSIS

    #include <sys/klog.h>

    int klogctl(int op, char *buf, int len);

    KLOG_CLEAR   1
    KLOG_APPEND  2

## DESCRIPTION

The kernel keeps a ring of the last 13122 characters it printed (boot
messages, crashes, core dumps, sysctl changes), each line stamped with
the uptime. It is read from `/proc/kmsg`, which is what dmesg(8) does.

**klogctl** changes it:

- `KLOG_CLEAR`: empty the ring. Root only. *buf* and *len* are not
  used.
- `KLOG_APPEND`: add the *len* chars at *buf* as a line, with a newline
  after it if it has none. Root only. At most 242 chars are taken; a *len* of 0
  or less adds nothing. The text goes into the ring only, not to the
  console.

libc's syslog() appends a record from root this way when syslogd does
not take it, so that `dmesg` shows it.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the effective uid is not 0.
- **EINVAL**: *op* is neither 1 nor 2.
- **EFAULT**: *buf* is outside the process.

## FILES

- `/proc/kmsg`: the ring, read-only.

## STANDARDS

klogctl is named after Linux's call, but it does only these two
operations; reading is done through /proc/kmsg.

## SEE ALSO

dmesg(8), sysctl(8), uptime(2)
