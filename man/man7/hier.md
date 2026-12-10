# HIER(7)

## NAME

hier - the layout of the file system

## SYNOPSIS

    /  /bin  /boot  /dev  /etc  /home  /lib  /pkg  /proc  /root
       /run  /sbin  /system  /tmp  /usr  /var

## DESCRIPTION

The base system, everything an update replaces, lives in one tree,
/system/A or /system/B, paired with the kernel slot it came with; the
kernel shows the running one as /usr. Everything else is outside the
pair and stays across updates (sysupdate(8)).

### In the base tree (/usr)

| path | what |
|---|---|
| /usr/bin | the commands; /bin is a link to it |
| /usr/sbin | the system's own programs (init, login, mount, fsck...); /sbin is a link to it |
| /usr/lib | libc.a, crt0.o, libsqlite3.a, libtls.a, os-release, modules/ (the kernel modules); /lib is a link to it |
| /usr/include | the C headers |
| /usr/src | the sources of the kernel, libc, the programs and the toolchain, with a Makefile: `cd /usr/src; make world` rebuilds trinix inside trinix |
| /usr/obj | what such a build makes (a cache) |
| /usr/etc/rc.d, /usr/etc/defaults | the services' scripts and defaults; /etc/rc.d and /etc/defaults are links to them |
| /usr/share/doc | the handbook (handbook/), the reference (reference/: the contracts of the OS, the network, the machines, the toolchain, Tryton), welcome, examples/ |
| /usr/share/man | the manual: manN/NAME.md (man(1), man(7)) |
| /usr/share/licenses | trinix's license (trinix), NOTICE, and the license text of each piece of others' software in the base; on trivm also TriLM's (trilm, and trilm.NOTICE: what the conversion changed), the model the base offers to download; a package's is in /pkg/share/licenses (a GPL package's NAME.SOURCE there says where its source is) |
| /usr/share/nn | the programs that run the neural networks (trilm.ty, serve.ty) |
| /usr/share/pkg/keys | the keys package and base indexes are signed with |
| /usr/share/deco | deco's menu, profile and help |

### Outside it

| path | what |
|---|---|
| /boot | kernel files and their symbol maps (kernel.map, kernel.A.map, kernel.B.map); the kernels themselves boot from the slots of the boot area |
| /dev | devices, the kernel's (devfs(4)): console, tty, null, zero, random, urandom, disk, pty0-7, pts/, the disks and their partitions |
| /etc | the machine's own settings: passwd, group, shadow, rc.conf, hosts, resolv.conf, profile, crontab, pkg.conf, hostname... An install keeps your copies |
| /home | the users' directories; /root is root's |
| /pkg | packages (pkg(8)): store/, profiles/, db/, and /pkg/bin and /pkg/share, links to the running release's profile |
| /proc | processes and the kernel's state, made by the kernel as they are read |
| /run | small run-time state cleared at boot (doas's persist timestamps in /run/doas) |
| /system/A, /system/B | the two base trees |
| /tmp | temporary files, anyone may write (mode 777) |
| /var | data that changes: db/nn (the networks' weights), db/sysupdate (the last base index and the login notice, sysupdate(8)), log/ (the services' logs, messages), run/ (pid files, utmpx: who is logged in), www/ (httpd's pages), cache/pkg, cache/sysupdate |

PATH is /bin:/sbin:/usr/bin:/pkg/bin: the base's commands first, then
the packages'.

## STANDARDS

POSIX names only /, /dev, /tmp and a few devices. The layout follows
the BSDs and Linux with a merged /usr; the A and B trees, /pkg and
/system are trinix's own. /usr/share/doc/reference/OS.md ("The base:
trees A and B") says how updates use them.

## SEE ALSO

intro(7), pkg(8), mount(8), kinstall(8), man(7)
