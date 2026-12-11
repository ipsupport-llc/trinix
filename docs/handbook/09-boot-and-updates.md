# Boot, updates and recovery

## Two of everything that an update replaces

The disk holds two kernels, in slots A and B, and two copies of the
base system, the trees /system/A and /system/B. Each kernel slot is
bound to a tree. The machine boots one pair; the other is the spare.

An update writes the spare pair (a new kernel into the idle slot, the
new base into the idle tree) while the system keeps running, and one
write to the disk's boot block switches to it. The new pair boots on
trial: once the system is up, init confirms it, and it stays. If the
new kernel fails its checksum, or does not come up within three boots,
the firmware goes back to the old slot, and the old base comes back
with it. Nothing has to be repaired by hand.

    sysctl kernel.bootslot kernel.basetree     # which pair runs
    cat /proc/bootinfo                         # what the firmware found: slots, tries, fallbacks

## Updating

The base updates within its release line: a system on 0.1 gets 0.1.1,
0.1.2 and so on (a release candidate 0.1.1-rc.1 comes before 0.1.1),
never 0.2. The mirrors in /etc/pkg.conf (chapter 11) hold the newest
base of each line, signed with the same key as the packages.

    sysupdate check        # is there a newer base? (pkg update asks too)
    sysupdate              # as root: write it into the spare pair
    reboot                 # start it
    sysupdate status       # what runs, what the spare tree holds, the last check

`sysupdate check` says `trinix 0.1.1 (Setun) is available: sysupdate`
when there is one, and from then on so does every login, until it is
installed. Nothing is fetched at boot or behind your back: the base
changes only when you run `sysupdate`.

`sysupdate` fetches the new base, checks it against its signed index,
writes it into the spare tree and its kernel into the spare slot, on
trial, and tells you to reboot. If the new kernel never starts well,
the firmware brings the old kernel and the old base back after three
tries (above); `sysupdate status` then shows the failed slot. It needs
room for the new base and its download (it says how much when there is
not enough) and refuses to write a second update before you rebooted
into the first.

Your files are not part of an update: /etc (your settings), /home,
/var and your packages in /pkg stay as they are, and the packages keep
working, since the release line is the same.

On the host, `trinix update` updates the emulator and its launcher; the
base inside your disk is updated from inside, with `sysupdate`.

From a source tree, with the emulator stopped, the host can also write
the build into the spare pair:

    sh os/install.sh --update out/disk-trivm.img
    MACHINE=riscv64 sh os/install.sh --update out/disk-riscv64.img

and inside a running development trinix, after `make mirror` and a
commit, `sysupdate` takes the new build from the mirror `./trinix.sh`
serves.

Inside trinix you can also rebuild and install a kernel alone (chapter
7): `make installkernel` in /usr/src puts it into the other slot, on
trial, on the same base tree.

### In the Proxmox VM

The Proxmox image (`trinix-VERSION-proxmox-x86_64.qcow2`) is a small
Alpine Linux that runs trinix on the trivm emulator, so two things
update, each on its own:

- **trinix's base and kernel**, from inside: on the VM's console
  (tty1 is trinix), as root, `sysupdate`, then `reboot`. The reboot
  stays inside the emulator; the VM keeps running. After it,
  `kinstall -l` shows the new slot as good.
- **The emulator**, on the Alpine host: Alt+F2 on the console (noVNC's
  menu sends it when the browser keeps the keys) gives its root shell.
  There `trinix update` fetches the newest emulator and launcher (the
  disk stays as it is), and `rc-service trinix restart` stops trinix
  cleanly (up to 60 seconds) and starts it on the new emulator; the VM
  stays on. Alt+F1 goes back to trinix.

```
# in trinix, as root
sysupdate
reboot
# on the Alpine host (Alt+F2)
trinix update
rc-service trinix restart
```

`sysupdate` reads /etc/pkg.conf (`mirror https://mirror.trinixos.com/`
in a release's image) and trusts the keys in /usr/share/pkg/keys.

## The boot menu

On a terminal the firmware waits a second for Esc:

    Esc: boot menu

The menu shows both slots, their state (good, trial, bad), their build
and whether their checksum is right. `a` or `b` boots that slot for
this boot only, `s` toggles single-user mode, `e` edits the boot
arguments, Enter boots. The boot argument `bootwait=N` waits N seconds
(0: never); with input from a pipe or a file the firmware does not
wait.

## Single-user mode

`./trinix.sh --single`, or `s` in the boot menu: a root shell on the
console, without /etc/rc, services or login. For repairs, and to get in
when a setting in /etc keeps the normal boot from finishing. `init 3`
goes on to the normal multi-user boot.

## After a power loss

Leaving the emulator with Ctrl-] is a power loss. The next boot finds
the disk not clean and runs `fsck -p` before mounting it read-write.
When fsck repaired something, the machine reboots once; when it cannot
repair the disk, it stays in single-user mode with / read-only, and you
run `fsck -y` by hand. Lost files end up in /lost+found.

From the host, with the emulator stopped:

    make fsck                 # check out/disk-trivm.img
    make fsck FIX=-y          # and repair it
    out/tfs fsck out/disk-riscv64.img -y      # the same for riscv64's

## The kernel's messages and settings

    dmesg                     # the kernel's log since boot
    sysctl -a                 # every setting (also as files in /proc/sys)
    sysctl net.core.somaxconn=256

The settings, /proc and the rest are in docs/OS.md.
