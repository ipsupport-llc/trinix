# POWEROFF(2)

## NAME

poweroff - stop or restart the machine

## SYNOPSIS

    #include <unistd.h>

    int poweroff(int code);

## DESCRIPTION

**poweroff** stops the machine at once. A *code* of 254 restarts it;
any other code powers it off, and the emulator passes it on as its
exit status. Only root may call it.

Before it stops, the kernel marks the root file system clean (it is
consistent at that point: the disk cache writes through and no call is
half done) and prints `trinix: shutdown` or `trinix: reboot`. It does
not stop processes or ask them to finish: that is the job of
shutdown(8) and init(8), which call poweroff last.

## EXIT STATUS

poweroff does not return when it succeeds; -1 and `errno` otherwise.

### Errors

- **EPERM**: the caller's effective uid is not 0.

## STANDARDS

poweroff is trinix's own; other systems have a reboot call that takes
a command. libc does not name it shutdown, which is the socket call.

## SEE ALSO

shutdown(8), init(8), remount(2)
