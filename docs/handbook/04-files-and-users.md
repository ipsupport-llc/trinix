# Files, disks and users

## Where things are

| path | what |
|---|---|
| /usr | the base system: programs, libraries, headers, sources. It is one of two trees, /system/A or /system/B, the one that goes with the kernel that booted (chapter 9); `sysctl kernel.basetree` says which |
| /bin, /sbin, /lib | links to /usr/bin, /usr/sbin, /usr/lib |
| /usr/src | the sources trinix rebuilds itself from (chapter 7) |
| /usr/share/doc | the greeting (`welcome`), examples (`examples/`), this handbook (`handbook/`) and the reference (`reference/`) |
| /usr/share/licenses | trinix's license and NOTICE, and the license of each program by others in the base (and of TriLM, the model trivm can download); a package's is in /pkg/share/licenses, and screen's screen.SOURCE there says where its source is |
| /etc | the machine's settings: users, rc.conf, the host name. /etc/rc.d and /etc/defaults are links into the base |
| /home | users' homes; root's is /root |
| /var | data that changes: /var/www (httpd), /var/db/nn (neural networks' weights), /var/log, /var/run |
| /boot | the kernels' symbol maps |
| /tmp | temporary files, writable by everyone |
| /proc | processes, harts, memory, the kernel's settings (/proc/sys) |
| /dev | devices: the console, terminals, /dev/null, /dev/random, the disk |

An update replaces /usr (the base) and leaves /etc, /home and /var as
they are. Keep your own programs and data in your home or in /var, not
in /usr.

## The disk

Each machine keeps the whole system in one disk image on the host:
out/disk-trivm.img and out/disk-riscv64.img. The image holds TFS,
trinix's file system: Unix-like, with inodes, directories, symbolic
links and permissions. Only the block differs:

| machine | block | a new disk |
|---|---|---|
| trivm | 2187 trytes | 59049 blocks (129 million trytes) |
| riscv64 | 4096 bytes | 49152 blocks (192 MB) |

`df` shows how full it is. A bigger disk, the files kept (with the
emulator stopped; N counts the machine's blocks):

    ./trinix.sh --disk 98415                  # trivm
    ./trinix.sh --arch riscv64 --disk 65536   # riscv64: 256 MB

The root file system is mounted read-only at boot and read-write once
the boot checks pass; `mount` shows how it is mounted, and
`mount -o remount,ro /` makes it read-only again.

## Copying files in and out

With the emulator stopped, the host tool tfs reads and writes an image
(here trivm's; riscv64's the same way):

    out/tfs ls   # out/disk-trivm.img /home/user
    out/tfs put  # out/disk-trivm.img notes.txt /home/user/notes.txt    text (UTF-8 to code points)
    out/tfs putb out/disk-trivm.img photo.jpg /home/user/photo.jpg    # bytes as they are
    out/tfs cat  # out/disk-trivm.img /etc/rc.conf
    out/tfs getb out/disk-trivm.img /home/user/photo.jpg back.jpg

On riscv64 text is UTF-8 already, so put and putb do the same: the
bytes go in as they are.

While it runs, use the network (chapter 6; trivm only for now): `wget` from inside, `scp`
in and out through ssh, `nc` for a quick transfer. A file of trytes (a
trinix program, say) crosses a byte-only channel in the byte view:
`tbytes` encodes and `tbytes -d` decodes, and `nc -T` does both.

## Users and groups

Accounts are in /etc/passwd, groups in /etc/group, as on any Unix;
the password hashes are in /etc/shadow, which only root can read.

    adduser alice               # a user, a group and /home/alice
    passwd alice                # set a password (root may set anyone's)
    su alice                    # become alice; su alone becomes root
    id                          # who you are

Files have an owner, a group and the usual rwx permissions (`chmod`,
`chown`, `chgrp`); set-user-ID programs work (su and passwd are).

Accounts without a password log in without one. Set passwords before
you open ssh to the network.

### Running a command as another user

Install OpenDoas with `pkg install doas` as root. Create a root-owned
`/etc/doas.conf` with mode 0644 or 0600. For example, the rule
`permit user as root cmd /bin/id args -u` permits the account named
`user` to run `doas /bin/id -u`. The user enters their own password.
To check that rule from the user account, run
`doas -C /etc/doas.conf /bin/id -u` with a readable configuration.
See doas(1) and doas.conf(5).
