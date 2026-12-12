# SHUTDOWN(8)

## NAME

shutdown, halt, poweroff, reboot - stop or restart the machine

## SYNOPSIS

    shutdown [-r | -h | -p] [now] [CODE]
    halt [CODE]
    poweroff [CODE]
    reboot

## DESCRIPTION

**shutdown** asks init(8) to take the system down: with -r, or under
the name **reboot**, to restart it; otherwise, and under the names
**halt** and **poweroff**, to power it off. halt and poweroff are the
same command.

init then stops the running services (`service -A stop`), runs
/etc/rc.shutdown, sends SIGTERM to every process, waits up to 3
seconds, sends SIGKILL to what is left, and powers off or restarts.
The kernel marks the disk clean on the way, so the next boot needs no
fsck(8). shutdown itself waits to be ended with the rest.

On VisionFive 2, halt and poweroff turn the heartbeat LED off and
ask the firmware to cut power. If the firmware call returns or is
unavailable, the serial console says it is safe to unplug the board.
A reboot uses the SoC watchdog if the firmware fails to restart it.

CODE, a number, is the emulator's exit status when the machine powers
off (0 by default); it lets a script on the host see how a run inside
trinix ended. A reboot ignores it.

When there is no init to ask (process 1 does not take the signal),
shutdown powers off or reboots directly, without the steps above.

Only root may do it.

## OPTIONS

- **-r**: reboot.
- **-h**, **-p**, **-P**: power off (the default).
- **now**: accepted and ignored: shutdown always acts at once.

## EXIT STATUS

shutdown does not return when it works. It exits 1 when the user is
not root or the power-off fails, 2 for a wrong command line.

## FILES

- `/etc/rc.shutdown`: run by init before the processes are ended
  (rc(8)).
- `/proc/sys/kernel/poweroff_code`: where CODE is left for init.

## EXAMPLES

    shutdown now
    reboot
    poweroff 3          # the emulator exits with status 3

## STANDARDS

Not in POSIX. There is no delay, no warning message to logged-in
users, and no way to cancel a shutdown once asked. `shutdown` works
like `init 0`, and `reboot` like `init 6`, except for CODE. Leaving
the emulator with Ctrl-] is a power loss, not a shutdown: the next
boot runs fsck.

## SEE ALSO

init(8), rc(8), service(8), fsck(8), runlevel(8)
