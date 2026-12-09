# INIT(8)

## NAME

init, telinit - process 1: boot the system and change its runlevel

## SYNOPSIS

    init
    init 0 | 1 | 3 | 6
    telinit 0 | 1 | 3 | 6

## DESCRIPTION

The kernel mounts the root file system read-only and starts
/sbin/init as process 1. **init** opens /dev/console as its standard
input, output and error, sets PATH, HOME, SHELL, TERM and USER for
root, and boots:

1. If the kernel says / was not cleanly unmounted (the sysctl
   `fs.was_clean`), init runs `fsck -p`. When fsck repaired the disk,
   init reboots. When fsck could not repair it, init goes to
   single-user mode and leaves / read-only, for you to run `fsck -y`
   and reboot.
2. Otherwise it remounts / read-write, and starts the login records
   afresh: /var/run/utmpx with one BOOT_TIME record (utmpx(5)).
3. It enters runlevel 1 when the boot arguments (`kernel.bootargs`)
   hold the word `single`, else runlevel 3.

In level 3 init runs a session on each terminal that ttys(5) names
(/etc/ttys, or /etc/defaults/ttys when there is none: the console and,
on a machine with a screen, its terminals ttyv0 to ttyv3), and starts
it again whenever it ends; in level 1, a root shell (`-sh`, in /root)
on the console alone. A terminal other than the console gets a session
of its own, with that terminal as its controlling terminal and TERM
from its ttys line; one whose device the machine lacks (a screen
terminal without a screen) is skipped. A session that ends within a
second is restarted after a pause, so a broken shell does not spin.
When a login session ends, init marks its login record DEAD_PROCESS.

At boot, after the remount, init makes the nodes of /dev that a system
installed by an older release lacks (the screen's terminals, the USB
disks), since an update brings no new nodes.

The first time the system reaches a session, init writes
`kernel.bootok = 1`: the kernel then marks the kernel slot it booted
from good. A kernel that kinstall(8) put on trial and that never gets
this far is replaced by the previous one after a few boots.

`init N` or `telinit N`, run by root as any other process, asks
process 1 to change to level N. They send it a signal: SIGTERM for 1,
SIGHUP for 3, SIGUSR1 for 0 and SIGUSR2 for 6; the digits 2, 4 and 5
are taken as 3. halt, poweroff, reboot and shutdown(8) send the same
signals. The emulator's power interrupt also sends SIGUSR1 to init.
On macOS and Linux, send SIGTERM to the emulator to request this
orderly halt. The default exit status from the emulator is 0.

## RUNLEVELS

- **1**, single-user: a root shell on the console, without login,
  services, /etc/rc.net or /etc/rc. For repairs, and for getting in
  when a setting keeps the normal boot from finishing. `init 3` goes
  on to multi-user.
- **3**, multi-user, the default. The first time init enters it, it
  runs, in this order: `sh /etc/rc.net` (the network), `pkg boot`
  (when packages are installed: /pkg/bin for the running release,
  pkg(8)), `service -A start` (the enabled services) and `sh /etc/rc`
  once (which sources /etc/rc.local). The exit status of /etc/rc goes
  to the system log. Then a login on each terminal of ttys(5).
- **0**, halt, and **6**, reboot: init stops the services
  (`service -A stop`), runs `sh /etc/rc.shutdown`, sends SIGTERM to
  every process (and SIGCONT, so that a stopped one takes it), waits
  up to 3 seconds for them, sends SIGKILL to the
  rest and powers off or restarts. The kernel marks the disk clean.
  At power-off the emulator exits with the code left in
  `kernel.poweroff_code` (see shutdown(8)).

Changing between 1 and 3 ends the current session, sends SIGTERM and
then SIGKILL to every process (services included), and starts the
new level's session. rc(8) describes the scripts.

## EXIT STATUS

Process 1 never exits. `init N` exits 0 when the signal was sent, 1
when it could not be (not root), 2 for a level that is not 0 to 6.

## ENVIRONMENT

init sets, for everything it starts: `PATH=/bin:/sbin:/usr/bin:/pkg/bin`,
`HOME=/root`, `SHELL=/bin/sh`, `TERM=xterm`, `USER=root`.

## FILES

- `/etc/rc.net`, `/etc/rc`, `/etc/rc.local`, `/etc/rc.shutdown`: the
  boot and shutdown scripts (rc(8)).
- `/sbin/fsck`, `/sbin/login`, `/bin/service`, `/bin/pkg`: what init
  runs.
- `/proc/sys/kernel/runlevel`: the current level (runlevel(8)).
- `/var/run/utmpx`: the login records (utmpx(5)).

## EXAMPLES

    init 1          # to single-user mode, ending every session
    init 3          # back to multi-user
    telinit 6       # reboot

## STANDARDS

Not in POSIX. Only the levels 0, 1, 3 and 6 exist, and there is no
inittab: what each level does is fixed
in init. The services, /etc/rc.net and /etc/rc run only the first
time level 3 is entered, so after `init 1` and `init 3` the services
are not started again; use `service -A start`. init knows nothing of
other terminals: the only session is on the console (others come in
over ssh, dropbear(8)).

## SEE ALSO

rc(8), shutdown(8), runlevel(8), login(8), fsck(8), service(8),
kinstall(8), pkg(8), ttys(5), utmpx(5), sh(1)
