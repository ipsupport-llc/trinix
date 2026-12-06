# INSMOD(8)

## NAME

insmod, rmmod, lsmod - load, unload and list kernel modules

## SYNOPSIS

    insmod MODULE
    rmmod NAME
    lsmod

## DESCRIPTION

A kernel module is an object file compiled against the kernel's
headers that adds code to the running kernel: a driver, or a network
protocol. It defines `mod_init`, run when it is loaded (a negative
result refuses the load), and may define `mod_exit`, run when it is
unloaded (a negative result, such as -EBUSY while it is in use,
refuses the unload). The modules that come with trinix are in
/lib/modules. The network uses `inet4` (IPv4) and an Ethernet driver.
/etc/rc.net tries `tnic` on the emulator and `gmac` for a selected
VisionFive 2 port. In single-user mode, load the modules by hand.

**insmod** loads MODULE: a path to an object file when it has a `/`,
else the name of /lib/modules/MODULE.o. The module's name is the file
name without its suffix. The linking is done here, in user space:

1. insmod links the object once with tld(1) to measure it;
2. it asks the kernel for that much memory (modalloc), which gives an
   address;
3. it links the object again at that address, against the running
   kernel's symbols, with `mod_init` as the entry;
4. it hands the image to the kernel (modload), which copies it in and
   calls `mod_init`.

The kernel's symbols come from /boot/kernel.A.map or /boot/kernel.B.map,
the map of the slot the running kernel came from, which kinstall(8)
writes; when that is missing, from /boot/kernel.map. The VisionFive 2
SD root supplies /usr/lib/visionfive2.map from the selected base tree.
On trivm the
image is a TRX file; on riscv64 it is raw bytes, linked near the
kernel because a module's calls into the kernel reach 2 GiB either
way. The temporary files are in /tmp.

**rmmod** unloads the module NAME: the kernel calls its `mod_exit` and
frees its memory.

**lsmod** lists the loaded modules from /proc/modules: name, size and
the address it was loaded at.

Loading and unloading need root.

## EXIT STATUS

0 on success; 1 when the module cannot be read, linked, or loaded or
unloaded (the kernel's refusal, or `mod_init` or `mod_exit` saying
no); 2 for a wrong command line. lsmod exits 1 when /proc/modules
cannot be read.

## FILES

- `/lib/modules/NAME.o`: the modules.
- `/boot/kernel.A.map`, `/boot/kernel.B.map`, `/boot/kernel.map`: the
  kernel's symbols.
- `/proc/modules`: what is loaded.

## EXAMPLES

    insmod inet4
    insmod /root/hello.o
    lsmod
    rmmod hello

## STANDARDS

Not in POSIX. Linking modules in user space is how Linux 2.4 did it;
insmod takes no module parameters, and nothing loads a module on
demand or tracks which modules need which. How to write one is in
/usr/share/doc/reference/OS.md, "Modules".

## SEE ALSO

kinstall(8), ifconfig(8), rc(8), dmesg(8), tld(1)
