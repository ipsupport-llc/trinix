# trinix — the operating system

trinix is a small Unix-like kernel for the trivm ternary machine
(`docs/ISA.md`). Processes run in user mode with their own page tables,
are preempted by the timer, and talk to the kernel through `TRAP`.
This file is the contract between the kernel, the C library and the
host tools.

## Boot

Every machine boots the same way: a small firmware of the machine's
own runs one shared boot program (os/boot/boot.c: the slots below,
trial and fallback, checksums, the menu, struct bootinfo) and starts
the kernel from slot A or B (docs/ARCH-PORT.md "The rule for every
port"). On riscv64 the firmware is os/boot/riscv64 (`bios.elf`, an ELF
at 0x84000000 that `trivm -m rv64 -d DISK` starts in M mode): its slots
hold the kernel's ELF file, which it reads into a staging area, checks,
and loads by its segments; it starts the kernel as the emulator would
(M mode, a0 = 0, a1 = the bootinfo). `trivm -m rv64 KERNEL.elf` still
runs a kernel directly (no slot; tests and bare programs). On the
VisionFive 2 with an SD root, U-Boot loads `Image` from FAT. The kernel
checks the SD boot block for a slot with the same build ID and uses its
base tree, preferring the active slot when both match. See the
[board guide](BOARDS.md#first-login-and-updates).

The steps on trivm are as follows.

1. The emulator loads `bios.trx` (os/boot/trivm/bios.c, start.tas; linked
   raw at 3^14 = 4782969, far above any kernel) and starts it.
2. The BIOS probes the machine, reads the boot block (disk sector 0),
   picks a kernel slot (below), loads that kernel to its load address
   (2187), checks its checksum, leaves the boot information at physical
   729 and jumps to the kernel's entry.
3. The kernel copies the boot information, sets up memory, mounts the
   root file system, creates process 1 from `/sbin/init` and starts
   scheduling.
4. The root file system is mounted **read-only**. Word 8 of the
   superblock says whether it was cleanly unmounted.
5. `init` (`os/sbin/init.c`) opens `/dev/console` as fd 0, 1, 2. If the
   disk is not clean it runs `fsck -p`; after a repair it reboots, and
   when fsck cannot repair it stays in single-user mode with `/`
   read-only. Otherwise it remounts `/` read-write (which marks the disk
   not clean) and enters the runlevel.

### The base: trees A and B

The base system (programs, libraries, headers, sources, the services'
scripts: everything an update replaces) lives in a tree, /system/A or
/system/B, paired with the kernel slots. The boot block records which
tree each slot uses (`BB_TREE`, <sys/boot.h>), and the kernel puts the
tree of the slot it booted from under /usr (the active slot's when it
was loaded directly): a lookup of `usr` in the root gives the tree, and
`..` from the tree gives the root (fs.c). /bin, /sbin and /lib are links
to /usr/bin, /usr/sbin and /usr/lib (merged /usr), and /etc/rc.d and
/etc/defaults are links into /usr/etc. Outside the pair: /etc (the
local settings), /home, /var (the networks' weights in /var/db/nn),
/boot, /tmp. The programs that run the networks (trilm.ty, serve.ty in
/usr/share/nn) are the base's and live in the tree.
`sysctl kernel.basetree` says which tree runs.

- **An update** (`sysupdate` inside trinix, from the signed base set
  of its release line on the mirrors, docs/PKG.md "The base set"; or
  `os/install.sh --update IMG` from the host) clears the idle tree,
  writes the whole base into it, and puts the kernel into the other
  slot bound to that tree, on trial (`kinstall -t TREE`): one write of
  the boot block switches both. If the new kernel never reaches a good
  start, the firmware's fallback (below) brings the old kernel back
  and with it the old tree. sysupdate refuses while the boot block's
  active slot is not the one running (an install waiting for its
  reboot, or a slot the boot menu picked): `kinstall -l` reads the boot
  block as it is now.
- **A kernel alone** (`kinstall`, `make installkernel`, `tfs kernel`)
  keeps the running tree: the new slot is bound to it.
- **Its version**: /usr/lib/os-release in each tree says which release
  of the line it holds (`TRINIX_VERSION`, docs/PKG.md "Releases"), so
  `sysupdate status` can name the running base and the idle one.
- **The host's tfs** resolves paths as the kernel does (links followed,
  /usr the active slot's tree; `$TFS_TREE=A|B` picks one), so
  install.sh, the ports' install.trinix and the suites name /bin, /usr
  and the rest as usual. `tfs cleartree IMG A|B` empties a tree;
  `tfs boot` shows each slot's tree; `tfs export IMG /usr DIR` copies a
  tree out (in the byte view, with a line per entry: type, mode, owner,
  size), which is how pkg/mkbase.py makes the base set.
- **/usr/obj** (builds inside trinix) is in the tree: a cache, gone
  from the idle tree when an update writes it.
- The suite baseab checks an update that switches both and a failed one
  that falls back to both; the suites sysupdate and rv64sysupdate the
  same from inside trinix, from a mirror. A disk from before the trees (a real /bin)
  is set aside by trinix.sh and made anew.

### Kernel slots A and B

The disk holds two kernels, slots A and B (the layout: "Disk layout"
below; the words: `<sys/boot.h>`). Each slot has its kernel's size,
load address, entry, a checksum, a state (empty, good, trial, bad), an
install generation and the build id (`#812 7f26fd0`, taken from the
kernel's version string). The boot block names the active slot and
keeps a tries counter.

- **Installing** (`kinstall KERNEL [MAP]` inside trinix, `tfs kernel IMG
  KERNEL [MAP]` on the host): the kernel goes into the slot that is not
  running (kinstall reads `kernel.bootslot`; tfs takes the slot that is
  not active, or the active one when that is itself an unconfirmed
  trial, so the last good kernel stays). Its blocks are written first;
  then one write of the boot block makes it the active slot, state
  *trial*, tries 0. MAP goes to `/boot/kernel.<slot>.map`, which
  insmod links modules against (the running kernel's own symbols).
  `tfs kernel` writes nothing when the active slot holds that kernel.
  The slot is bound to the running tree, or with `kinstall -t A|B` (and
  `$TFS_TREE` for tfs) to the tree named: an update's. `kinstall -l`
  prints the boot block as it is on the disk now: the running and the
  active slot, the tries, and each slot's state, tree and build id.
- **Checksum.** Fletcher's sum over the kernel's words, each reduced
  modulo the prime 1594301 (< 3^13), so it is the same on trivm and on
  a 64-bit host. The BIOS loads the slot and sums it; a mismatch marks
  the slot bad, makes the other one active, and boots the other one.
- **Tries.** Before booting a *trial* slot the BIOS adds one to the
  counter. Once the system is up, init writes `kernel.bootok = 1`, and
  the kernel marks the slot good and clears the counter. When the
  counter has reached the boot block's limit (3; `tfs boot IMG tries N`)
  the BIOS marks the slot bad and boots the other one. Both fallbacks
  are said on the console by the BIOS and in the kernel log
  (`boot: slot B failed (...); running slot A`), and show in
  /proc/bootinfo.
- **The moment of a good start** is init's, just before its first
  session begins: after /etc/rc.net and /etc/rc in level 3, at once in
  level 1. A kernel that panics or hangs while mounting, checking or
  starting the system (fsck, modules, the network) never gets there.
  Remounting / read-write would be too early (rc loads modules); waiting
  for a login would be too late (nobody may log in). An fsck repair
  reboots before that point, so it costs a try: hence 3.
- **The boot menu.** On a terminal the BIOS prints `Esc: boot menu` and
  waits a second; Esc opens the menu, any other key boots at once. It
  does not wait when the console is a pipe or a file (CON_TTY,
  docs/ISA.md), nor when input is already waiting (that input belongs to
  the system). The boot argument `bootwait=N` waits N seconds anyway
  (the boot suite uses it), `bootwait=0` never. In the menu: `a`, `b`
  boot that slot this time only (the active slot stays), `s` toggles
  `single`, `e` edits the boot arguments (Backspace, ^U clears), Enter
  boots. Each slot is shown with its state, generation, build id, size,
  tries and whether its checksum is right.
- **A compressed kernel on riscv64.** A slot of the binary TFS is 128
  blocks (512 KiB), and the kernel outgrew it (USB, the display, the
  screen's terminals). So the kernel links to `kernel-full.elf` (at
  0x80000000, with its symbols: kernel.map and backtraces come from it)
  and `kernel.elf`, what goes into a slot, the base's `/boot/kernel.elf`
  and what `trivm -m rv64 kernel.elf` runs, is that kernel compressed
  (tools/kzip.c): one segment at 0x83000000, below the firmware at
  0x84000000 and above the kernel's .bss, holding a decompressor
  (os/boot/riscv64/kzstub.tas), a header and the kernel's loaded bytes
  in the LZ4 block format. Its first words are the kernel's (a jump over
  KERNEL_SMODE), so the firmware enters it in S mode as before; it
  decompresses to the link address, zeroes .bss, runs FENCE.I and jumps
  to the kernel's entry with a0-a7 untouched (it uses only t0-t6 and
  s2-s7). The other harts never pass it: the kernel starts them at
  ap_entry through SBI HSM; when the emulator runs the file itself and
  starts every hart at the entry, hart 0 goes on and the others wait, as
  the kernel has them do. The kernel's version line is in the header
  uncompressed, so the build id in the slot, `kinstall -l` and
  /proc/bootinfo are as they were. kzip decompresses its output and
  compares before it writes it. The ratio is about 47% (2026-12-06:
  471,861 bytes of text and data in 222,829), so a slot takes a kernel
  of about 1.1 MB, and old disks need nothing. Inside trinix
  `make kernel` builds the same file (/bin/kzip, /usr/src/Makefile).
  The board's Image, which U-Boot boots from the FAT partition, stays
  uncompressed: booti can take a gzip or LZ4 Image only with
  `kernel_comp_addr_r` and `kernel_comp_size` set in U-Boot's
  environment, which the boards' default boot command does not do.
- **Old disks.** The first format (version word 0: one kernel in blocks
  1..243) still boots, without slots. `tfs upgrade IMG` makes slots in
  place: the superblock, inodes and bitmap move up, the data blocks in
  the way move to free space (as `tfs grow` does), and the kernel
  stays as slot A. trinix.sh does this for out/disk-trivm.img (keeping the
  disk as it was in out/disk-trivm.img.v1). Words 1..5 of a new boot block
  always describe the active kernel, so a BIOS of the first format
  boots it too.

### Boot information

The BIOS leaves `struct bootinfo` (`<sys/boot.h>`) at physical 729, in
page 0, which is never a page frame: magic, version, size; memory,
harts, devices present (console and whether it is a terminal, disk and
its size, NIC and MAC, RTC, timer, ENTROPY); the boot argument line
(from `trivm -B`, as the menu left it); the slot booted, the active
slot, a fallback and its reason, whether the menu picked it, the try
number, the generation, size, checksum and build id of the kernel. The
kernel copies it first thing (bootinfo.c), before the harts are
counted and memory is handed out, and takes the size of memory, the
number of harts and the boot arguments (`kernel.bootargs`) from it;
without one (an older BIOS) bootinfo.c alone asks the machine (MEMSZ,
NHARTS, BOOTARGS). It shows it in the boot log, `/proc/bootinfo`,
`kernel.bootslot` (A, B, or - for an old disk) and `kernel.bootok` (1
once init confirmed the start).

On x86-64 the second-stage loader (os/boot/x86_64, from our MBR)
takes the BIOS's role for the slots and leaves the same
information for the kernel at a fixed address; under QEMU
-kernel there is no slot (`kernel.bootslot` is `-`).

A RISC-V Image under standard SBI builds the same information from
the device tree. The `/chosen/bootargs` property supplies boot
arguments. The initrd is the default live root disk. On VisionFive 2,
`root=mmcblk1p2`, for example, chooses the second primary MBR partition
on the SD card and uses it as the whole kernel disk. The PCIe/xHCI
USB path (keyboards, mice, sticks) is on unless `usb=0` turns it off; a
missing or failing controller or device is logged and does not stop
the boot.
`kernel.bootslot` shows `-` on this path. See [RISC-V boards](BOARDS.md).

### Runlevels and shutdown

| level | meaning |
|-------|---------|
| 1 | single-user: a root shell on the console, no login, no /etc/rc |
| 3 | multi-user (default): `/etc/rc.net`, the enabled services, `/etc/rc` once (it sources `/etc/rc.local`), then `login` |
| 0 | halt |
| 6 | reboot |

Boot arguments choose the start: `trivm -B single` (`./trinix.sh
--single`, or `s` in the boot menu) starts in level 1;
`kernel.bootargs` shows them. `init N`
(also installed as `telinit`) switches; `runlevel` prints the current
one. Leaving a level ends its session.

`halt`, `poweroff`, `reboot` and `shutdown [-r] [code]` ask init. Init
stops the services (`service -A stop`), runs `/etc/rc.shutdown`, sends SIGTERM to every process, waits up to 3
seconds, sends SIGKILL to what is left, and powers off (the code
becomes the emulator's exit status). The kernel flushes the disk before
marking it clean and flushes the clean flag before powering off.
On VisionFive 2, OpenSBI handles power-off. If the board stays powered,
the console gives instructions for unplugging it. The reboot path has
a SoC watchdog fallback (docs/BOARDS.md).

On macOS and Linux the first SIGTERM or SIGHUP sent to the emulator
acts as a power button. SIGHUP covers terminals and sessions that
signal the emulator when they close. The device raises IRQ 5 on hart 0
and the kernel sends SIGUSR1 to init once its handler is ready. The
firmware leaves its boot menu to pass the request to the kernel. Init
enters level 0 and the emulator normally exits with status 0. The
emulator delivers an outstanding request again if the guest reboots
during shutdown or boot-time repair. A further SIGTERM or SIGHUP,
SIGKILL, or Ctrl-] forces an exit. The next boot checks a disk left
unclean. On Windows the console handler requests shutdown on close,
logoff or system shutdown events it receives, within the time Windows
allows the process to run.

### Services

As in the BSDs: a service is a script in `/etc/rc.d` built on
`/etc/rc.subr`, and `/etc/rc.conf` says which run. Defaults live in
`/etc/defaults/rc.conf`, which an install replaces. Your
`/etc/rc.conf` overrides it and is kept.

| file or command | what |
|---|---|
| `/etc/defaults/rc.conf` | Service defaults, including `NAME_enable` and flags |
| `/etc/rc.conf` | your values (`httpd_enable="YES"`) |
| `/etc/rc.d/NAME` | sets `name`, `command`, `command_args`, maybe `start_precmd` (runs first) and `start_postcmd` (gets the new pid; failing, it stops the service); then `load_rc_config; run_rc_command "$1"` |
| `/etc/rc.subr` | start (when enabled), onestart (anyway), stop, restart, status, enabled, rcvar |
| `service NAME CMD` | runs `/etc/rc.d/NAME CMD`; `enable`/`disable` set `NAME_enable`; `-l` lists, `-e` the enabled ones |
| `sysrc NAME[=VALUE]` | reads or sets a value in `/etc/rc.conf`; `-x NAME` removes it |

A service runs in the foreground of a background job: its pid is in
`/var/run/NAME.pid`, its output in `/var/log/NAME.log`. Stopping sends
SIGTERM, waits up to 5 seconds, then SIGKILL. At boot init runs
`service -A start` after `/etc/rc.net`; at shutdown `service -A stop`
(the running services, in reverse order) before `/etc/rc.shutdown`.
When enabled, `syslogd` starts before other services, `ntpdate` right
after it, and both stop after them. It waits for its socket at startup. The `cron` service runs
the sbase scheduler in the foreground with the root-owned
`/etc/crontab`. Its format is five time fields followed by the command.
Send SIGHUP to the pid in `/var/run/cron.pid` to reload the table.

The other services shipped: `httpd` (port 80, /var/www) and `dropbear` (ssh,
its host key made on the first start). httpd starts as root, binds its
port (below 1024 only root may) and then runs as the system account
httpd (uid and gid 80, home /var/www, shell /sbin/nologin: `httpd -u
httpd`, in httpd_flags); an install adds that account to a kept
/etc/passwd and /etc/group. httpd serves only what lies under its
directory once links are followed (libc's `realpath`, which follows
every symbolic link as POSIX asks): a link to /etc answers 404. In sh, `cmd &` runs a simple command in the
forked child itself, so `$!` (and a service's pid file) is the
program's pid:

    sysrc dropbear_enable=YES       # or: service dropbear enable
    service dropbear start

The `ntpdate` service runs once, in the foreground, before login. It
logs its result to syslog, which falls back to the kernel log when
syslogd is disabled. Its default `ntpdate_enable=AUTO` enables it
only if `kernel.wallclock` is 0. Use YES or NO to override that
choice. `ntpdate_servers` is a space-separated list of up to three
servers and defaults to `pool.ntp.org`. A board using static IPv4
needs its address and route configured in `/etc/rc.net` and its DNS
servers in `/etc/resolv.conf` before the service runs.

### Mounts

The root is the machine's disk (on a VisionFive 2 the partition `root=`
names, docs/BOARDS.md), proc is on `/proc`, devfs on `/dev`; up to 7
TFS file systems on block devices may be mounted besides
(os/kernel/fs.c "mounts"). Each has its own superblock, block rotor and
read-only flag (`struct mount`, `mounts[0]` the root); inodes and
buffers carry the file system's number (`ip->dev`, `b->dev`), so the
same inode or block number on two file systems never meet in the
caches. A mounted file system hides the directory it is mounted on:
path lookup goes on at its root on reaching that directory, and `..`
of its root goes up from the directory. Links and renames between file
systems fail with EXDEV, removing or renaming a mount point with
EBUSY. A mounted disk takes no raw writes through /dev (EBUSY), its
whole disk and partitions neither. A mounted disk's failure (an I/O
error, a USB stick pulled) does not stop the machine as the root's
does: that file system turns read-only and reads give zeros until it
is unmounted.

Syscall 60 `mount(path, flags, device)` (mount(2)) mounts (flags 2,
with 1 read-only), unmounts (4, with 8 force) and remounts (`/` or a
mounted root: 1 read-only, 0 read-write). A file system not cleanly
unmounted mounts only read-only (EUCLEAN). Unmounting waits for nothing
in use (EBUSY: a working directory, an open file, a mount inside);
a read-only remount for no file open for writing. Each disk is marked
clean when it goes read-only, is unmounted or the machine shuts down.
On a read-only file system every change fails with EROFS: creating,
writing, truncating, removing, renaming, linking, chmod, chown, utime.
Devices stay writable.

`mount -a` (mount(8)) mounts /etc/fstab's TFS entries (fstab(5)),
`fsck -p` first where the pass field is not 0; init runs it once `/`
is writable. fdisk(8) writes GPT or MBR tables and has the kernel read
them again (BLKRRPART); newfs(8) makes a TFS on a partition.

### fsck

`/sbin/fsck [-n|-y|-p] [-f] [device]` checks `/dev/disk` with the same
code as `tfs fsck` on the host (`tools/tfsck.h` over
`tools/tfscore.h`): inodes and block pointers (a block claimed twice
stays with the first claim, every later one gets a copy), the directory
tree, the block bitmap, unreferenced inodes, and link counts. Repair
recreates a missing `..` from the directory's unique parent. It
reconnects an orphan directory and its descendants under /lost+found,
creating that directory as needed. It leaves directories with
ambiguous parentage or cycles for manual repair. A clean disk is
skipped unless `-f`; repairs need `/` read-only; a successful repair
marks the disk clean. The same source checks trivm's TFS on trivm and
the binary TFS on riscv64 (tfscore.h's layout is chosen when it is
compiled: `TFS8` on a binary machine), and init's boot-time check
works the same on both.

## Physical memory

```
 0            page 0: struct bootinfo at 729 (from the BIOS)
 2187         kernel image (text, data, bss), linked raw at 2187
 ...          kernel stack (16 pages, allocated at boot)
 page frames  everything above the kernel: user pages, page tables,
              disk buffers' are inside the kernel's bss
 MEMSZ        top (3^17 trytes = 59049 frames by default; trivm -m
              sets it, up to 3^19 trytes; the launcher gives 3^18)
```

The kernel runs in supervisor mode with physical addressing and IRQs
disabled. It is never interrupted: IRQs reach it only as exceptions
from user mode, or through polling while idle (`WFI`, then `IPEND`).

## User address space

```
 page 0                unmapped: catches null pointers
 2187                  text  (read-only pages)
 next page             data, bss
 brk                   heap, grows up with sbrk() (up to a page below mmap_lo)
 ...                   gap
 mmap_lo               memory mappings (mmap), placed from MM_TOP down
 MM_TOP                USTACK_TOP - USTACK_MAX - one page
 USTACK_TOP-…          stack, grows down on demand (page faults), USTACK_MAX at most
 USTACK_TOP = 43046721 (3^16; PTLEN = 19683 pages, page table = 27 frames)
```

3^16 is as far as a 17-trit MOVI immediate reaches, so every user
address can be loaded in one instruction. fork, exit and the page
counts walk only the pages below the break and from the lowest
mapping (or, without one, the stack) up: the gap is not looked at.
On riscv64 USTACK_TOP is 0x10000000 and USTACK_MAX 2048 pages of 4096
bytes.

Text pages are mapped read-only. A store there, an access to page 0 or
to the gap kills the process with a fault message on the console.

## Memory mappings

mmap, munmap and mprotect (os/kernel/mmap.c, `<sys/mman.h>`) map
pages in the gap. A process has at most 64 mappings, kept sorted in a
frame of their own (`struct tgroup`'s vma, nvma, and mmap_lo, the
lowest start, which bounds sbrk). Without MAP_FIXED a mapping goes in
the highest free range below MM_TOP; MAP_FIXED takes a page-aligned
address between a page above the break and MM_TOP (EINVAL elsewhere)
and first removes what is mapped there.

- **Pages.** A mapping has an array with a frame per page (0: not
  touched yet); the array holds a reference to each frame, and a PTE
  another. A page is mapped when it is first touched, by a page fault or
  by the kernel's own access (va2pa: read() into a mapping), with the
  mapping's protection; a new anonymous page is zero.
- **Protection.** PROT_WRITE maps the page read-write, any other
  nonzero protection read-only (PROT_WRITE implies PROT_READ; PROT_EXEC
  is not enforced: trivm's PTEs have no execute bit, riscv64's user
  pages are all executable). PROT_NONE removes the PTEs and keeps the
  frames, so the contents come back with the next mprotect. mprotect
  works on mapped pages only (ENOMEM for a page in no mapping) and
  splits mappings at its boundaries.
- **munmap** removes whole pages of mappings in its range (none is not
  an error), splitting at the boundaries; their PTEs and frames go,
  then a TLB shootdown (as for sbrk shrinking). munmap and mprotect
  take an address in the gap only, from a page above the break (EINVAL
  below it, as for MAP_FIXED).
- **fork** copies a private mapping's touched frames and shares a
  MAP_SHARED one's (untouched pages get frames first, so both sides see
  the same ones); the threads of a process share everything. exec and
  exit free the mappings after the page table (uvm_free, then mm_free).
- **Files.** MAP_PRIVATE reads the file's pages into fresh frames at
  mmap time (pages past the end are zero, writes stay in the process).
  MAP_SHARED of a file uses one object for the file (struct shobj, 32
  at once system-wide) whose frames hold the file from its first page:
  every mapping of the file, in any process, maps those frames, so an
  offset whose pages up to the mapping's end outnumber all frames is
  ENOMEM. A writable one needs the file opened for reading and writing
  (EACCES), and the object is written back to the file, up to its size
  then, when its last mapping goes; a mapping made writable by mprotect
  counts as writable. Not coherent with read() and write() of the
  file in between; there is no msync write-back (libc's msync only
  checks its arguments). /dev/zero mapped is anonymous memory; other
  devices, pipes and sockets give ENODEV.
- Arguments: lengths are rounded up to pages, addresses and file
  offsets must be page aligned (EINVAL), an unknown descriptor is EBADF.

Initial stack at process start (`exec`):

```
 sp+0   argc
 sp+3   argv  (pointer to a NULL-terminated array of string pointers)
 above  the argv array and the strings
```

## Exceptions and the trap frame

Every exception enters `trap_entry` (os/kernel/arch/trivm/entry.tas). It saves the
interrupted context into the current process's trap frame:

```
 tf[1..26]   r1..r26
 tf[27]      EPC
 tf[28]      ESTAT
```

Only os/kernel/arch/trivm/mtrap.c and machine.h's system call macros
(`arch_sysarg`, `arch_sysret`, `arch_restart`) touch the frame; they
name the slots (os/kernel/arch/trivm/machine.h):
`TF_A1`..`TF_A4` (r1..r4: arguments, r1 the result), `TF_SP`, `TF_FP`,
`TF_LR`, `TF_PC` (EPC), `TF_ST` (ESTAT); the frame is `TF_WORDS` (29)
words.

then switches to the kernel stack and calls `trap()` in C. When `trap()`
returns, `trap_return` restores whatever process is now current and
executes `RFE`.

Blocking system calls use restart semantics: when a call must wait, the
kernel marks the process sleeping and moves its EPC back to the `TRAP`
instruction. When the process is woken it simply executes the call again.
A call therefore only blocks before it has changed any state, or keeps
what it changed in the thread and finds it on the next run (a named
pipe's open: "Named pipes").

### Floating point

On trivm the FPU works on the integer registers, so the frame above is
all of a process's state. On riscv64 the f registers are separate
(os/kernel/arch/riscv64/entry.tas, mtrap.c); the frame there is x0..x31,
sepc, sstatus, fcsr and f0..f31 (`TF_WORDS` 67, `TF_FCSR`, `TF_F0`).
The contract, for any machine with its own floating-point registers:

- A process runs with them on (riscv64: sstatus.FS Initial at exec),
  all zero, rounding to nearest.
- They belong to the thread: saved on every entry where the thread
  changed them since they were loaded (FS Dirty), loaded on the way
  back unless the hart still holds that thread's values. The kernel
  itself never uses them; it runs with FS Off, so a floating-point
  instruction in the kernel traps.
- fork and a new thread start with a copy of their creator's; exec
  zeroes them.
- A signal handler starts with fresh ones (zero, FS Initial); the
  interrupted values are part of the frame pushed on the user stack,
  and sigreturn takes them back from there.

The signal frame (mtrap.c `arch_sig_push`, `arch_sig_pop`) is the trap
frame copied onto the user stack, then a word with the thread's signal
mask from before the handler, which sigreturn (36) puts back ("Signal
masks and timers"), a word with the call to make again after the
handler (its number, 0 none: the thread's restart state, which the
frame keeps while the handler runs and sigreturn puts back), then the
signal's siginfo_t. The handler's
arguments are the signal, the siginfo's address and a null context:
on trivm three words at sp, below the frame (which starts three words
above sp; also in r1..r3); on riscv64 the frame is 16-aligned at sp
and they are in a0..a2. The trampoline only makes the call 36.
- A core dump has them after the integer registers (riscv64:
  `CORE_NREGS` 65, x0..x31, f0..f31, fcsr).

## Kernel stacks

Every thread has a kernel stack of its own (KSTACK_PAGES frames, taken
when its process-table slot is first used and kept for the slot's next
threads) and a saved kernel context (os/kernel/proc.c). Kernel code can
therefore sleep anywhere and go on where it stopped.

- **Switching.** A thread in the kernel gives the hart up with
  schedule(): arch_switch (entry.tas on both machines) saves what calls
  preserve (trivm: sp, fp, lr, r9..r14, r16..r23; riscv64: sp, s0, ra,
  s1..s11) and resumes the hart's scheduler, a loop on the hart's own
  stack. The scheduler polls the IRQs (the kernel runs with them off),
  picks the next thread round robin and switches to it; it goes on
  where it gave the hart up, on whichever hart, or, new, in
  thread_start, which leaves for user mode as a trap would. The
  scheduler sets the hart's trap stack (trivm kstack_tops[h], riscv64
  rv_harts[2h]) to the running thread's, so traps land on it.
- **Sleeping.** ksleep(chan) sleeps until wakeup(chan) and returns
  (ksleep_until adds a deadline; a signal wakes too, so callers loop on
  their condition). sleep_on, the restart form, stays for the calls
  that are restarted from the top after a wakeup (pipes, sockets, wait).
  The per-call state (blocked, restarted, namei_err, irq_from_user,
  unlock_ok) is saved in the thread across a switch.
- **The file system lock.** A disk whose requests sleep (the board's SD
  on its interrupt) lets other threads into the kernel meanwhile, but
  file system operations must not interleave. A system call that may
  touch the file system, a fault, signal delivery and a thread's exit
  take a ticket and wait for their turn (fs_enter); the lock is held
  for the whole call and handed to the next ticket at its end, so none
  starves. Calls that only move data through a pipe, a socket or a
  terminal, poll and the clock pass by it. With synchronous disks (the
  emulator) it costs nothing.
- **Kernel threads.** kthread_start(fn, name) runs fn in a thread that
  never leaves the kernel (usbd, the USB hotplug thread); signals pass
  it by.
- **Exit.** A thread that ended is switched away from before any other
  hart can take the kernel lock and reuse its slot, so a stack is never
  in use twice.

## SMP

trinix runs on every hart of the machine, up to NCPU = 8 (trivm -c N,
trivm -m rv64 -c N; ./trinix.sh starts 4).

- **Booting.** Hart 0 boots. When init is ready (smp_start), it gives
  every other hart 16 frames of kernel stack and starts it at ap_entry
  (trivm: HART_PC, HART_START; riscv64: SBI hart_start through the
  resident firmware, docs/ARCH-PORT.md "SBI"). The hart sets its trap
  vector and its timer, takes the lock and looks for work.
- **One big kernel lock** (os/kernel/smp.c), taken with CAS when a hart
  enters the kernel and dropped with CAS on the way back to user mode.
  - The holder owns the scheduler, process and file tables, user mappings
    and the current thread globals. See the network locks below.
  - trap_entry touches no kernel data before the lock: on trivm the
    trap frame address is in the hart's SCRATCH1 and its stack comes
    from kstack_tops[HARTID]; on riscv64 the frame is in sscratch and
    its x0 slot points to the hart's struct (stack, id).
- **Per hart** (struct cpu): the current process and trap frame (the
  globals cur and curtf are loaded from it on entry and saved on
  exit), need_resched and the tick counts.
- **Scheduling.**
  - The run queue is shared; a process runs on one hart at a time, and
    any hart picks any RUNNABLE process.
  - A hart with nothing to run drops the lock and waits in WFI. A hart
    that leaves a process runnable sends an IPI to an idle one (trivm:
    the IPI register; riscv64: SBI send_ipi, a supervisor software
    interrupt).
  - Writing PTBR flushes the TLB, so moving a thread between harts
    needs no shootdown; removing mappings of a process whose threads run
    on other harts does (see Threads).
- **Timers.** Every hart's timer accounts its ticks and asks for a
  reschedule. Hart 0 also keeps time for everyone: load average,
  alarms, timeouts. The emulator delivers device IRQs to hart 0.
  On a board the PLIC routes each source to its kernel.irq.* hart.
- **Seen from user space.** /proc/cpuinfo has a `processor` entry per
  hart and a `harts` line, /proc/stat has a cpuN line per hart, and
  `nproc` prints the count. With SBI/FDT, processor entries are in
  logical order and identify the hardware hart, compatible string, ISA
  and timer from its CPU node. Instruction and cycle counts are for
  the hart serving the read, in thousands since it joined the kernel.
  A count is unavailable if firmware denies access to its CSR.

- **Network locks.** The order, outermost first, is
  1. The big kernel lock (BKL), when needed. Interrupts stay disabled.
     AF_UNIX uses this alone. No sleeping, scheduling or taking the
     BKL while holding any of the following locks.
  2. A reader slot per hart for the configuration. Packet processing,
     socket operations and timers use their own slot. A writer takes
     all slots in order under the BKL for module registration and
     removal, changes to interfaces, routes and filter rules, or a
     consistent snapshot. The slot pins the module and its tables.
  3. One Internet socket. The listener owns children until accept.
     A detached TCP connection has its own lock. Lookup takes a hash
     stripe only long enough to find a stable slot, releases it, then
     locks the owner and checks the match again. A timer checks one
     slot at a time. Bind, insertion and removal update the index
     under its stripe while holding the socket.
  4. Transport index stripe, pf/NAT shards (in increasing order),
     per-interface neighbours, one device queue, capture descriptor.
     Release the filter shards before sending a rejection. Each queue
     has separate receive and transmit locks of equal rank. A driver
     claims received buffers under the receive lock, releases it for
     input and takes it back to return buffers to DMA. Forwarding can
     therefore take the outgoing transmit lock even on the same port.
     Packet scratch space and checksum flags belong to the hart.
  5. Leaf locks for frame allocation and the random generator.
- **Network wakeups.** An Internet socket or capture descriptor has
  a permanent link at its wait channel. Under the object's lock a
  producer queues it once. The BKL holder detaches pending lists and
  clears each link before calling wakeup (including poll and kqueue).
  A second event either joins that wakeup or queues a new one. No
  allocation or fixed queue limit is needed. A readiness probe never
  drains notifications. The BKL stays held from the final readiness
  test through publication of the wait. Code which gave it up must
  recheck before sleeping.
- **NIC interrupts.** Entry, selecting an IRQ and completing a PLIC
  claim use the BKL. The hart acquires its configuration reader
  slot to pin the handler, drops the BKL for the driver batch
  (including input, forwarding, transmission and delayed ACKs),
  then releases the slot before taking the BKL again. On a poll
  from the scheduler it first switches to the idle page table and
  idle thread. Its previous thread can run elsewhere immediately.
  A change of PLIC routing during a batch takes effect after the
  claim completes, with the claiming context still enabled.
- **Network timers.** On hart 0 the BKL covers hardware link
  management and logging. The hart keeps its reader slot and drops
  the BKL for polling, loopback and the family timers. TCP keeps the
  next deadline in the stable slot. A tick locks the current owner
  of a due slot and checks the connection again before acting.
- **Memory shared with input.** A leaf spin lock in mem.c protects
  frame claims, reference counts, the allocation hint, free count and
  balloon reporting flags. A new run is reserved before zeroing, and
  only a BKL holder can request balloon deflation. Unmapping removes
  PTEs in batches of up to 128 and keeps the old references through
  TLB shootdown, since a NIC can reuse a free frame immediately.
  Realtime setters exclude configuration readers so BPF timestamps
  see a consistent anchor.

- **Work without the lock.** Zeroing and copying whole pages runs with
  the big lock let go (smp.c `unlocked_begin`/`unlocked_end`): the frame
  is already taken, the buffer pinned, the pages the process's own. It
  happens only where a call site says no kernel scratch buffer is in use
  (`UNLOCK_OK`): fork's copy, sbrk, stack growth on a fault, and loading
  a program in exec (whose argument buffer is per call for that reason).
  For Internet read, write, sendto and recvfrom, descriptor lookup
  and page pinning use the BKL. A busy count holds off final close.
  On SMP the hart releases the BKL before locking the socket for
  data transfer and protocol processing. User pages stay referenced
  through concurrent unmap. The socket lock covers both the ring and
  its backing frames. Loopback delivery follows socket unlock, still
  outside the BKL. The hart releases its configuration slot before
  taking the BKL back. On EAGAIN it checks the socket event number
  under both locks. A change since the failed attempt means retry.
  Otherwise it retains the BKL through sleep_on. A racing last close
  cancels a pending wait and the last active call finishes the close.
- **SD I/O waits.** On VisionFive 2 with an SD root and an interrupt,
  a transfer keeps the calling thread's kernel stack on its hart and
  uses a spare stack there for scheduling and interrupts. The caller
  resumes under the lock on the same hart after an SD event or timer
  wake. One transfer owns the controller and retains the caller's cache
  reference until completion. Other filesystem operations, faults and
  signal delivery wait at trap boundaries while that operation has
  live filesystem state. Established pipe, socket and terminal I/O
  from other processes can run, as can device interrupts. IRQ
  handlers must leave filesystem work to process context.
  Not for a process with several threads: another thread could change
  the page table while the lock is let go, so its page work keeps the
  lock (`UNLOCK_OK` checks `nthreads`).
  Measured on `make -j4 toolchain` at 4 harts: kernel steps -45%, time
  spinning on the lock 47% -> 22% of them; the build's wall time is set
  by its own serial steps (links), so it stays at ~2.5 s.
- **Lock checks.** `BKL_HELD` in frame_alloc, bread, iget, sleep_on and
  wakeup panics when a hart gets there without the lock. `NET_HELD`
  checks network registration, input, transmit and deferred wakeups.
  Taking the BKL, sleeping or scheduling under a network lock panics.
- **Kernel profile.** `trivm -K FILE` samples "hart pc lr" every 997
  supervisor steps; map the pcs with out/os/kernel.map.
- **vmcheck.** `trivm -B vmcheck` turns on a debug mode (mem.c and
  arch/trivm/pmap.c): every
  free frame holds a poison value, taking a frame checks it was not
  written while free, and a page table from the pool must be all zero;
  a violation panics with the frame. Slow; for hunting races.

## Threads

A process has one or more threads (os/kernel/thread.c, libc
`<pthread.h>`). A thread is a slot of the process table; the threads of
a process point to one `struct tgroup`: the address space (page table,
heap and stack bounds), the open files and close-on-exec flags, the
limit on them (RLIMIT_NOFILE, "Limits"), the working directory and the
signal handlers. Each thread has its own trap
frame, tid, pending signals and sleep state (the kernel stack is the
hart's, as for any process). NPROC counts threads: 1024 on the binary machines, 256 on trivm (2026-12-11;
it was 64, which capped httpd's fork per connection near 50 clients).

- **Ids.** `pid` is the process id, the same for all its threads;
  `tid` is the thread's own (the first thread, the leader, has tid =
  pid). getpid() gives the pid, gettid() the tid. Ids, process group,
  session, terminal and umask are per process: a change by one thread
  is copied to the others.
- **thread_create(pc, sp, ctid)** (71) starts a thread at pc with stack
  sp; its other registers are the caller's, r1 is 0, fp and lr are 0.
  The tid is stored at ctid (if not 0) before the thread runs; when the
  thread ends that word is set to 0 and woken as a futex (join).
- **thread_exit()** (72) ends the calling thread. The last thread to end
  ends the process with status 0. A leader that ends before the others
  stays a zombie that wait() does not take until the process has ended.
- **exit() and fatal signals** end the whole process: the status is that
  of the first, the other threads are marked, woken and sent an IPI, and
  leave at their next way through the kernel. Memory and files go with
  the last thread, so no thread runs on a freed address space and exit
  needs no TLB shootdown.
- **exec** in a process with threads first checks that the file exists,
  then marks the other threads and sleeps (by restart) until they have
  left; the caller becomes the leader (tid = pid). A failure after that
  point leaves the process with one thread.
- **fork** copies the calling thread only (POSIX).
- **Signals** sent to a process go to one thread: the leader while it
  runs, else the first remaining thread; signals pending on a thread
  that ends, blocked ones too, move to another. Handlers are shared. A fault kills the
  process.
- **wait()** belongs to the process: any thread may wait for its
  children (it sleeps on the group).
- **futex(addr, op, val, timeout_ms)** (73), keyed by the physical
  address of the word, an int (a word on trivm, 4 bytes on riscv64).
  WAIT (op 0) compares the word with val (on trivm with CAS: a word is
  three tryte stores to the other harts) and sleeps, all
  under the big lock, so a WAKE after a store to the word is never
  lost; -EAGAIN when it differs. A woken waiter is flagged and returns
  0 on its restarted TRAP without comparing again; -ETIMEDOUT after
  timeout_ms (0: none); -EINTR after a signal. WAKE (op 1) wakes up to
  val waiters and returns how many.
- **gettid()** (74). **guard(va, on)** (75) unmaps (on) or maps again,
  zeroed (off), the heap page at va: libc's stack guard pages.
- **TLB shootdown.** Removing mappings (sbrk shrinking, a guard page,
  munmap, mprotect)
  while threads of the process run on other harts: the caller asks each
  such hart (a word per hart, by CAS) and sends it an IPI. The hart
  flushes and answers while waiting for the BKL or a network lock.
  The caller retains the old frames until all harts answer. A machine
  with remote TLB flush (riscv64, the SBI fence) does it directly and
  does not wait for the other harts to reach a lock. Pages pinned for
  a copy without the BKL (netio.c) are why fork copies writable pages
  instead of sharing them while any are pinned (mem.c uvm_copy). Adding mappings needs
  no shootdown because a TLB holds no empty entries.
- **Page faults** of a thread on a page another thread mapped meanwhile
  just return.

libc's side (os/lib/pthread.c, stdlib.c):

- **Stacks and errno.** A thread's stack is a region of 3^11 = 177147
  trytes aligned to its size, from sbrk (reused after join, never given
  back); its lowest page is a guard page and its top holds the thread's
  block (`struct __pthread`: tid, errno, start routine, keys). So
  `__self()` is sp rounded down to the region plus a constant, and
  `errno` is `*__errno()`, a word in that block. The main thread runs on
  the process stack (sp at or above 3^16 - 256 pages) and has a static
  block. sysret (sys.tas) stores errno through `__errno`.
- **Locks** are words changed only by `__cas` (sys.tas, the CAS
  instruction): 0 free, 1 taken, 2 taken with sleepers (futex), after
  Drepper. malloc/free and stdio (one recursive lock for all streams;
  the getc/putc macros' fast counters stay 0) take them once a second
  thread was made, not before. fork takes both around the call.
- POSIX: pthread_create/join/exit/detach/self/equal, attributes
  (detach state, stack size up to the fixed one), mutexes (normal,
  recursive, error-checking), conditions (with timedwait), barriers,
  once, keys, pthread_atfork; `sysconf(_SC_NPROCESSORS_ONLN)` = the harts.
- Semaphores (`<semaphore.h>`, os/lib/sem.c): a count that is a futex
  word, so one in a MAP_SHARED mapping works between processes; named
  ones are files /tmp/sem.NAME mapped shared ("Memory mappings").

## Modules

Loadable kernel modules (os/kernel/module.c; examples in os/modules,
installed in /lib/modules):

- **Writing one.** A module is an object compiled against kernel.h. It
  defines `long mod_init(void)` (a negative result refuses the load)
  and may define `long mod_exit(void)` (a negative result refuses the
  unload, e.g. -EBUSY while it is in use). It calls the kernel by name:
  kprintf, frames_alloc, irq_register and the rest.
- **Linking happens in user space**, as Linux 2.4 did it:
  1. `insmod NAME` asks the kernel for memory (modalloc, 61);
  2. it links /lib/modules/NAME.o there with
     `tld -r -b BASE -K /boot/kernel.map -e mod_init`, against the
     running kernel's own symbols;
  3. it hands over the image (modload, 62).

  The kernel copies the image in and calls mod_init. `rmmod NAME`
  (modunload, 63) calls mod_exit and frees the memory. `lsmod` and
  /proc/modules list what is loaded. All three are for root only.
- **The kernel map.** /boot/kernel.map is installed with the kernel;
  `make installkernel` in /usr/src writes it too, so modules always
  link against the kernel that runs.
- **Device IRQs.** `irq_register(n, fn)` gives IRQ n (4 and up: the
  network is 4) to a module's handler. The BKL protects dispatch.
  IRQ_NET runs the handler under a configuration reader slot
  with the BKL released on SMP.
- **Big tables** belong in frames from frames_alloc in mod_init, not in
  the module's bss: insmod links and copies the whole image, bss
  included (inet4.ko keeps its TCP and UDP tables that way).
- **The network** uses tnic.ko (the NIC driver) and inet4.ko (IPv4)
  on top of the core in os/kernel/net.c, on both machines. See
  docs/NET.md.
- **Machines.** On trivm the image is a TRX file; on riscv64 tld -r
  writes the raw bytes from BASE (the first link, which measures the
  image, is made at RAM_BASE: a module's calls into the kernel reach
  2 GiB either way), and the kernel runs FENCE.I before mod_init.

## System calls

`TRAP n` with arguments in r1..r4; the result comes back in r1. A
negative result is `-errno`. The C library wraps each call and sets
`errno`.

| n  | call                         | n  | call                          |
|----|------------------------------|----|-------------------------------|
| 1  | exit(code)                   | 16 | unlink(path)                  |
| 2  | fork()                       | 17 | fstat(fd, st)                 |
| 3  | read(fd, buf, n)             | 18 | kill(pid)                     |
| 4  | write(fd, buf, n)            | 19 | uptime() → ms                 |
| 5  | open(path, flags)            | 20 | poweroff(code)                |
| 6  | close(fd)                    | 21 | lseek(fd, off, whence)        |
| 7  | wait(&status) → pid          | 22 | getcwd(buf, n)                |
| 8  | exec(path, argv)             | 23 | procinfo(slot, info)          |
| 9  | getpid()                     | 24 | setpgid(pid, pgid)            |
| 10 | sbrk(n) → old break          | 25 | tcsetpgrp(pgid, fd)           |
| 11 | sleep(ms)                    | 26 | dup2(old, new)                |
| 12 | dup(fd)                      | 27 | getppid()                     |
| 13 | pipe(fds)                    | 28 | rename(old, new)              |
| 14 | chdir(path)                  | 29 | ioctl(fd, req, arg)           |
| 15 | mkdir(path)                  |    |                               |

Open flags are binary, as in POSIX: `O_RDONLY 0, O_WRONLY 1, O_RDWR 2,
O_CREAT 64, O_TRUNC 512, O_APPEND 1024`.

`struct stat` is nine words: `dev, ino, type, nlink, size, mtime, mode,
uid, gid` (size in trytes, mtime in seconds since 1970). Types: 1 directory, 2 file,
3 device, 4 pipe, 5 symlink, 6 socket.

## Users and permissions

- **Ownership.** Every inode has POSIX permission bits (`rwxrwxrwx`,
  setuid 04000, setgid 02000), an owner uid and a gid.
- **Ids.** A process has real and effective ids. Executing a setuid file
  sets the effective uid. Root (euid 0) passes every check, but still
  needs an x bit to exec.
- **Checks.**

  | operation                          | needs                       |
  |------------------------------------|-----------------------------|
  | open                               | r or w on the file          |
  | exec                               | x on the file               |
  | path lookup                        | x on every directory        |
  | create, unlink, link, rename       | w and x on the parent       |
  | chdir                              | x on the directory          |
  | chmod                              | owner or root               |
  | chown, shutdown, writing /dev/disk | root                        |
  | chroot, mknod of a device, klog    | root                        |
  | lowering a nice value              | root                        |
  | kill                               | the target's real uid, or root |

- **New files** get `mode & ~umask` (umask 022 by default). `access`
  checks with the real ids.
- **System calls.**

  | n  | call         | n  | call                    |
  |----|--------------|----|-------------------------|
  | 40 | getuid       | 45 | setgid                  |
  | 41 | geteuid      | 46 | chmod(path, mode)       |
  | 42 | getgid       | 47 | chown(path, uid, gid)   |
  | 43 | getegid      | 48 | umask(mask)             |
  | 44 | setuid       | 49 | access(path, mode)      |

  File times and sizes, process groups and *at calls:

  | n  | call                    | n  | call                         |
  |----|-------------------------|----|------------------------------|
  | 50 | ftruncate(fd, len)      | 54 | fchmod(fd, mode)             |
  | 51 | truncate(path, len)     | 55 | wait4-style wait(&st, nohang)|
  |    |                         | 85 | waitpid(pid, &st, options) ("Job control") |
  | 52 | utime(path, mtime)      | 56 | getpgid(pid)                 |
  | 53 | futimens(fd, mtime)     | 57 | atbase(fd): the next path lookup starts at fd's directory (for the *at calls) |
  |    |                         | 108 | fchown(fd, uid, gid): chown's rules, on an open file |
  |    |                         | 109 | kqueue() (kqueue(2), kqueue.c) |
  |    |                         | 110 | kevent(kq, &args): the changes, the events, a timeout in ms (struct kevent_args) |

  `open` takes a third argument, `mode`.
- **Accounts.**
  - `/etc/passwd` has the fields `name:x:uid:gid:gecos:home:shell`;
    the hash lives in `/etc/shadow` (mode 600, the Linux line
    `name:hash:lastchg:min:max:warn:inactive:expire:flag`, aging fields
    empty). An empty hash means no password. libc's `getpwent` hands a
    caller who can read the shadow file (root) the real hash and
    everyone else `x`; `getspnam` (`<shadow.h>`) reads the shadow
    fields directly. A passwd field that is not `x` (an old inline
    hash, `*`, `!`) is used as it is. Hashes come from the libc `crypt`
    (os/lib/crypt.c; on riscv64 a native 64-bit SHA-512):
    SHA-512-crypt (`$6$salt$...`, 5000 rounds, about two seconds on
    trivm), the format glibc systems use; the old `tri1$` hashes
    still verify, and `passwd` replaces them.
  - `/etc/group` is `name:x:gid:members`.
  - A login shell (`login` starts it as `-sh`) reads `/etc/profile`,
    then `~/.profile`. The default profile sets a coloured `PS1`
    (`\u@\h:\w\$`, bash escapes). Interactive `sh` edits lines in raw
    mode: Tab completion of commands, paths and `$variables` (Tab Tab
    lists), Up/Down history saved in `~/.sh_history`, and emacs keys;
    `help` lists them.
- **Logging in.** init runs `/sbin/login`. Writing a user name to
  `/etc/autologin` skips the prompt; the tests use this.
- **Login records.** `who` reads who is logged in from
  `/var/run/utmpx`, which libc's `<utmpx.h>` reads and writes
  (os/lib/utmpx.c: `setutxent`, `getutxent`, `getutxid`, `getutxline`,
  `pututxline`, `endutxent`). The file is an array of `struct utmpx`
  as the machine lays it out in memory, one record per terminal line;
  `pututxline` replaces the record with the same `ut_id` (the line's
  last four characters) or appends one, so the file stays small. It
  finds the record and writes it under `flock(LOCK_EX)`, so two
  sessions that start at once do not both append at the same place.
  Who writes:
  - init, at boot, after / is read-write: a new file with one
    `BOOT_TIME` record (`who -b`);
  - login, before it becomes the user's shell: `USER_PROCESS` for its
    terminal (`console`), the user and its pid;
  - init, when that session's process ends: the record becomes
    `DEAD_PROCESS` (`who -d`);
  - dropbear, for a session with a pty: `USER_PROCESS` for `pts/N` with
    the client's host when it starts, `DEAD_PROCESS` when it ends
    (ports/crypto/dropbear/config.h turns its utmpx code on).
  An exec session without a pty (`ssh host cmd`) gets no record.
- **Commands.** `su` and `passwd` are setuid root. Also available: `id`,
  `whoami`, `who`, `chmod`, `chown`, `chgrp`, `adduser`, `uname`, `hostname`.

Exit status from `wait`: `code` for a normal exit, `-signal` style
negative values for a killed process (`-9` kill, `-11` fault).

## Files

Files hold trytes. A text file stores one character (Unicode codepoint)
per tryte; binary files (executables) store words as three trytes, low
tryte first. Reading a directory returns its raw 27-tryte entries.

The x86-64 virtio balloon has no device node. Its kernel thread
takes frames for inflation and returns them after deflation. It
also reports memory statistics and can lend freed 2 MiB runs for
host discard. The allocator holds a reference on each reported
frame until completion. A frame becomes eligible again on the next
ordinary last release. See balloon(4).

On x86-64, `/dev/vport/NAME` (major 20, minor the virtio port id)
is a named byte stream for root outside jails. The kernel polls the
control and data queues each tick and wakes readers, writers, poll
and kqueue on the port's channel. See vport(4) and qemu-ga(8).

Devices: `/dev/console` (major 1) is the terminal. In canonical mode it
has a line discipline: echo, backspace, `^U` kills the line, `^D` ends
input, `^C` interrupts the foreground process group (set with
`tcsetpgrp`) and `^Z` stops it ("Job control").

`ioctl` supports `TCGETS`, `TCSETS`, `TCSETSW`, `TCSETSF`,
`TIOCGWINSZ`, `TIOCSWINSZ`, `TIOCSCTTY`, `TIOCNOTTY`, `TIOCGPGRP`,
`TIOCSPGRP` and `FIONREAD` on terminals, with Linux numbering and flag
values (`<termios.h>`, `<sys/ioctl.h>`), and `FIONBIO` on any file.
The kernel honours `ISIG`, `ICANON`, `ECHO`, `ICRNL`, `VMIN`/`VTIME`
and `OPOST`/`ONLCR`: on a pty it adds the CR itself; on the console it
tells the machine (CON_MODE, ISA.md), which writes a newline to the
host's terminal as CR LF while both are on and as a bare line feed when
either is off (screen and other full-screen programs move the cursor
down with it). The RV64 hardware console stages received UART bytes
during transmission. The line discipline retains type-ahead across
mode changes without a flush and delivers canonical input one line
at a time. A `VTIME` read times out through the
process's sleep deadline. `/dev/null` is major 2. `/dev` itself is
the kernel's (os/kernel/devfs.c, devfs(4)): like /proc, a directory
on disk whose lookups and listing are answered from what is there now,
virtual inodes from `DEV_INO`, nothing made or changed in it. The
disks drivers find (the SD card mmcblk1, nvme0n1, USB sticks sda..)
register in the raw-disk registry (os/kernel/blkdev.c: a name, a size
in 512-byte sectors and the driver's read/write call), which reads a
whole disk's MBR or GPT and registers each partition as a disk of its
own (mmcblk1p1, nvme0n1p2, sda1); `/proc/partitions` lists them. They
are major 12, minor the registry slot plus 40 times the slot's
generation, so a descriptor of a stick that went away opens nothing
else (ENXIO). `/dev/mmcblk1p1` is a board's SD boot partition, raw,
for root only (bootfat(8)). `/dev/bpf` (major 9)
is the cloning Berkeley Packet Filter device: root-only packet capture
and injection with classic BPF filters, the BSD `BIOC*` ioctls,
buffered `bpf_hdr` records, timestamps, promiscuous mode and direction
selection (bpf(4), docs/NET.md). `/dev/mouse` (major 14) gives the
mice's records (USB HID on boards, PS/2 on x86-64) to one reader,
moused(8), which works the pointer, selection, paste, the wheel and
mouse reports through its ioctls (mouse(4)). `/dev/log` is not a device but
devfs's link to `/var/run/log`, syslogd's AF_UNIX datagram socket
(mode 666), there only while syslogd runs ("Kernel log, sysctl,
statfs").

`more [FILE...]` pages files, or standard input with no arguments; keys
come from `/dev/tty`, so `ls -l /bin | more` works. The window size is
read with `TIOCGWINSZ`, with one row reserved for a reverse-video prompt
showing the name, percentage for regular files, and `(END)` at EOF.
Space/f advances a page, Enter/j a line, b/k goes back a page, g/G goes
to the start/end, /text searches forward, n repeats, :n/:p changes files,
h shows keys and q quits. Lines wrap, tabs use eight-column stops,
control characters are displayed as caret notation, and code points that
could break the terminal (bidi and zero-width characters, U+2028/2029,
U+FEFF, negative trytes) are shown as dim `<U+XXXX>`. Search matches
literal displayed text. Input is cached in memory as needed for backward
movement; G and an unsuccessful search read to EOF. Redirected output is
copied unchanged, without paging. Exit and ^C restore the terminal modes.

The same program is also installed as `less`, which adds the usual
options and keys when run under that name: -N shows line numbers, -S
chops long lines (Left/Right scroll sideways), -i makes search
case-insensitive, +/text starts at the first match and +N at line N.
Up/Down/Left/Right, PgUp/PgDn and Home/End move, ?text searches
backward, n/N repeat the search in the same or the opposite direction
with matches in reverse video, and F follows a growing file like
`tail -f` until ^C. less does not quit at the end of the last file;
q quits.

### Record locks

`fcntl(fd, F_GETLK | F_SETLK | F_SETLKW, struct flock *)` (os/kernel/flock.c),
POSIX's advisory record locks, with Linux's values: `F_GETLK` 5,
`F_SETLK` 6, `F_SETLKW` 7; `l_type` `F_RDLCK` 0, `F_WRLCK` 1, `F_UNLCK`
2; `struct flock { short l_type, l_whence; off_t l_start, l_len; pid_t
l_pid; }` (`<fcntl.h>`).

- A lock belongs to a process and a file (its inode, whatever
  descriptor set it) and covers the units `[l_start, l_start + l_len)`
  from `l_whence` (`SEEK_SET`, `SEEK_CUR`: the descriptor's offset,
  `SEEK_END`: the size); `l_len` 0 runs to the end and beyond, a
  negative `l_len` ends at `l_start`. The units are the file's: trytes
  on trivm, bytes on binary machines. Locks may lie past the end.
- Shared (`F_RDLCK`, the descriptor must be readable) locks of several
  processes may overlap; an exclusive one (`F_WRLCK`, writable) conflicts
  with any other process's lock on the same units. A process has one
  lock on a unit: a new lock or `F_UNLCK` replaces what it covers of
  the process's own, so ranges split and touching ranges of a type
  merge.
- `F_SETLK` fails with EAGAIN on a conflict; `F_SETLKW` sleeps until
  the conflicting lock goes and the call restarts ("Blocking =
  restart": a signal handler ends the wait with EINTR unless it has
  SA_RESTART, sigaction(2)), or fails with EDEADLK when the holder is itself waiting
  for a lock the caller holds. `F_GETLK` reports the first conflicting
  lock (`l_whence` `SEEK_SET`, the holder in `l_pid`), or sets `l_type`
  to `F_UNLCK`.
- Closing any descriptor of the file releases all the process's locks
  on it (POSIX's rule, even when another descriptor stays open); exit
  and exec's `FD_CLOEXEC` closes do the same. A child does not inherit
  its parent's locks.
- The locks are a table growing in chunks (ktab.c), up to
  `kernel.maxlocks` (sysctl, default 4096; ENOLCK beyond);
  `kernel.nlocks` counts them.
- Not done: mandatory locks, open file description locks
  (`F_OFD_*`), a timeout for `F_SETLKW`.

### flock

81 `flock(fd, op)` (os/kernel/flock.c, `<sys/file.h>`): BSD's whole-file
locks, `LOCK_SH` 1, `LOCK_EX` 2, `LOCK_NB` 4, `LOCK_UN` 8.

- A lock belongs to an open file (struct file): dup and fork share it,
  a second open of the same file is another owner, and the open file's
  last close releases it. The descriptor's mode does not matter.
- Shared locks of several open files may be held together; an
  exclusive one conflicts with every other. A conflict sleeps on the
  record locks' channel and the call restarts, or fails with EAGAIN
  (EWOULDBLOCK) under `LOCK_NB`. Changing the type of a held lock when
  it must wait releases the old one first (as on Linux).
- They live in the record locks' table (an entry with its open file
  set) and meet only each other: fcntl's locks and flock's are apart.
  Pipes and sockets: EINVAL.

### Named pipes

80 `mknod(path, mode, dev)` (os/kernel/fifo.c): mode's `S_IFMT` bits
pick a FIFO (`S_IFIFO`, anyone) or a character device (`S_IFCHR`, root;
dev `major * 256 + minor` as `<sys/sysmacros.h>` makes it, minor below
81); the permissions are mode's less the umask; any other type is
EINVAL. libc's `mkfifo` is mknod with `S_IFIFO`.

- A FIFO is an inode of type 4 with no blocks. Opening it gives an end
  of one pipe (file.c's, a frame of buffer) that the in-core inode
  points to while anyone has it open or waits to; when the last one
  goes, the pipe and its data go. The pipe counts its readers and
  writers, and the openers of each side ever (`ropens`, `wopens`).
- Open waits as POSIX says: `O_RDONLY` until a writer has the FIFO
  open, `O_WRONLY` until a reader has. `O_RDWR` never waits and is both
  a reader and a writer (as on Linux; POSIX leaves it undefined). With
  `O_NONBLOCK` a reader opens at once and a writer with no reader fails
  with ENXIO.
- A waiting opener counts as a reader or writer from the start, so two
  openers that wait for each other meet, and an `O_NONBLOCK` writer
  succeeds while a reader waits. Its thread keeps a record ("Blocking =
  restart"): the inode, with a reference of its own, the role, and the
  other side's openers count when the wait began. The open ends when
  the other side is open or that count has moved (an opener came and
  went meanwhile, as Linux's r_counter and w_counter); the restarted
  call takes the record's inode without a second lookup and does not
  count itself twice. The record is undone, its count given back, when
  a signal handler is about to run (the open returns EINTR, SA_RESTART
  or not), when the thread ends (exit, a fatal signal, SIGKILL, a
  sibling's exec), and when the open fails after all (ENFILE). The
  descriptor is taken before the FIFO is looked at, so an open that
  fails with EMFILE never counts as an opener and wakes no one.
  A signal without a handler leaves the wait alone, and so does a stop:
  a stopped opener stays counted and goes on waiting when it continues.
- Once open, the ends follow the pipe rules (pipe(2)): a read with
  nothing to read returns 0 when no writer is left, else waits (EAGAIN
  with `O_NONBLOCK`); a write with no reader left gets EPIPE and
  SIGPIPE. poll on a reader that opened `O_NONBLOCK` before any writer
  reports no POLLHUP until a writer has come and gone (as on Linux).
- fstat gives the inode (type 4); lseek ESPIPE. A FIFO may be opened
  for writing on a read-only root.

### Metadata ordering

The kernel writes a new directory's inode and its `.` and `..` entries
before publishing its name. Directory entries can cross a disk block,
so the kernel writes the name and flushes before setting the aligned
inode word that makes the entry visible. For rmdir and unlink it clears
and flushes that word before recycling the inode. Truncation flushes
detached block pointers before their blocks can be reused. New
directory blocks and indirect tables are initialized before a pointer
can reach them.

Renaming a directory reserves the destination before clearing the old
name and, for a move between parents, updating `..`. It flushes those
changes before publishing the destination. If power fails in between,
fsck can reconnect the orphan subtree. For other files the destination
is durable before the old name is cleared. TFS has no journal.

"Flushes" above are ordering points (fs_order in bio.c), not requests
to the host: the buffer cache is write-through and the emulator hands
every sector to the host OS at once, so a guest power loss or a killed
emulator keeps the program order of the writes. Only a crash of the
host itself could reorder them; asking the host to sync the image at
every directory change (F_FULLFSYNC on macOS) doubled the time of file
system work, so the host sync stays at sync(2), unmount and halt.

### sync

82 `fsync(fd)`, fd −1: sync (os/kernel/bio.c, sysfile.c). The buffer
cache is write-through: a block is with the emulator when bwrite
returns, and the emulator hands it to the disk image at once, so there
is nothing left in the kernel to write. What remains is the host's own
cache: the call sends the disk's flush command (docs/ISA.md "Device and
control registers", BLK_CMD 0), and the emulator fsyncs the image
(FlushFileBuffers on Windows) before the command retires.
On SD, each write waits for the card to report ready. The flush
checks card readiness under the same controller ownership.

- libc: `sync()` is the call with −1; `fsync(fd)` and `fdatasync(fd)`
  flush the whole disk too, after checking fd: EBADF for a descriptor
  that is not open, EINVAL for a pipe, FIFO, socket or device other
  than /dev/disk. EIO when the host's flush failed.
- An emulator older than the command refuses it (status −1). fs_init
  sends one flush at boot to find out; when it was refused, the calls
  return 0 at once (each write already reached the host's file). A
  flush the host could not make has status −2: the command is there,
  and the call returns EIO (a failure at boot leaves the calls on).
- The emulator skips the host's flush when nothing was written since
  the last one, so calling sync in a loop costs the host nothing.
- fsync and fdatasync accept a descriptor open for reading only: POSIX
  asks for a valid descriptor and no more (EBADF otherwise).
- The emulator flushes the image itself when the guest powers off or
  reboots and when it exits with a disk (Ctrl-], a fatal error).
- kinstall fsyncs /dev/disk after the new kernel's blocks and again
  after the boot block that switches to it.

### Pseudo-terminals

On binary machines, both ends pass UTF-8 bytes through the line
discipline. On trivm the slave uses trytes and the master uses the
UTF-8 byte view.

os/kernel/pty.c. `/dev/pty0..7` are the masters (major 6), `/dev/pts/0..7`
their slaves (major 7); libc's `openpty` finds a free pair (opening a
master in use gives EBUSY). The slave is a terminal like the console,
with the same line discipline (tty.c). The master is the other end:

- What the master writes is the slave's input (echo, ^C, lines); what
  the slave writes, after OPOST/ONLCR, and the echo are what it reads.
- **On trivm**, the master side is bytes and the slave side is
  characters, in the byte view of `<tbytes.h>`: the master reads the UTF-8 of each character
  (a tryte v >= 0 is U+v; v < 0 the 4-byte UTF-8 of U+10000-v) and its
  UTF-8 becomes characters. A sequence split between two calls is kept
  for the next one; a byte that starts no valid sequence is a character
  of its own value. So an sshd or a terminal emulator passes bytes and
  programs on the slave see characters, as on the console.
  `TIOCSCHARS` (1) puts a master in character mode instead, for a
  program whose own terminal is one of trinix, such as screen: it
  passes the window's characters on as they are (without it, a bullet
  came out of screen over ssh as "â¢", UTF-8 encoded twice).
- Closing the master hangs the slave up: its reads return 0, its writes
  EIO, and the session's leader and foreground group get SIGHUP. When
  every slave file is closed the master reads 0.
- `TIOCSWINSZ` on either side sets the window size and sends SIGWINCH
  to the foreground group; termios calls on the master work on the
  slave's modes, as on Linux.

### Sessions and controlling terminals

Every process starts in session 0 with the console as its controlling
terminal. `setsid()` (66) makes the caller the leader of a new session
and process group with no terminal (EPERM for a group leader). A
session leader without a terminal that opens a pty slave (without
`O_NOCTTY`) or calls `TIOCSCTTY` on one takes it as its controlling
terminal; `/dev/tty` (major 8) is the caller's controlling terminal
(ENXIO without one). The foreground process group belongs to each
terminal: `tcsetpgrp(fd, pgid)` (25, with the fd) sets it for the
terminal of fd, which must be the caller's, to a group of the caller's
session (EPERM otherwise, EINVAL for pgid ≤ 0); TIOCSPGRP is the same
call. When a session leader with
a pty exits, the terminal's foreground group gets SIGHUP and the
session loses the terminal.

### Job control

A process can be stopped as a whole (os/kernel/proc.c): its threads
keep their states (a sleeper keeps its channel and deadline) but the
scheduler passes them over until it continues. ps, top and
/proc/PID/status show it as `T (stopped)`; procinfo (23) reports state 5.

- **Stop signals.** SIGSTOP (19), SIGTSTP (20), SIGTTIN (21) and
  SIGTTOU (22) stop the process by default; the stop happens when the
  signal is sent (a blocked one: when it is taken), so a sleeping
  process stays asleep. The parent hears of it at once, while a thread
  may still be running on another hart (until the IPI brings it in): a
  system call that such a thread makes after the stop does not start;
  it runs when the process continues (or never, when SIGKILL or an
  exit ends the thread first). So a stopped process starts no system
  call (a tcsetpgrp, a write) after its parent has seen the stop. A
  fork whose copy (made with the kernel's lock let go) is overtaken by
  a stop is undone and made again when the process continues, so no
  new child runs in a stopped job. SIGTSTP, SIGTTIN and SIGTTOU do nothing to a
  process in an orphaned process group: one where no member has a
  parent in another group of the same session (init counts as outside).
  SIGSTOP cannot be caught or ignored.
- **SIGCONT** continues a stopped process when it is sent, even when it
  is ignored or caught (then the handler also runs), and discards its
  pending stop signals; a stop signal discards a pending SIGCONT.
  Other signals sent to a stopped process wait until it continues,
  except SIGKILL, which ends it at once.
- **The parent** gets SIGCHLD on a stop and on a continue (`SA_NOCLDSTOP`
  is not honored), and `waitpid` (85) reports them: pid > 0 that child,
  -1 any, 0 the caller's group, < -1 group -pid; options `WNOHANG` 1,
  `WUNTRACED` 2 (a stop: status `sig << 8 | 0177`), `WCONTINUED` 8 (a
  continue: `0xffff`). The status is POSIX's (`<sys/wait.h>`). As POSIX
  has it, a stop is reported once and only while the child is still
  stopped, a continue once until the child stops again: the group keeps
  one event (struct tgroup's waitev), the last of the two, so a stop
  that a continue overtook before the parent waited is not reported.
- **Orphans.** When a process exits and that leaves a group orphaned
  (its own, or a child's) with a stopped member, every member gets
  SIGHUP and then SIGCONT. init's shutdown sends SIGCONT after SIGTERM.
- **The terminal** (os/kernel/tty.c, POSIX 11.1.4): `^Z` (VSUSP, with
  ISIG) sends SIGTSTP to the foreground group. A process in a
  background group of its controlling terminal's session that reads
  the terminal gets SIGTTIN for its group (EIO when SIGTTIN is ignored
  or blocked, or the group is orphaned); one that writes with TOSTOP
  set, sets the modes (TCSETS*) or calls tcsetpgrp gets SIGTTOU (the
  call goes on when SIGTTOU is ignored or blocked; EIO for an orphaned
  group). The call starts again when the process continues; with a
  handler it fails with EINTR. None of this applies to init's children
  (process group 1), nor to an orphaned group while the terminal's
  foreground group has no members (a new login on the console after a
  shell's end). A group with a live shell above it is stopped even
  then: the foreground group is gone only for the moment between the
  end of a job and its shell taking the terminal back.

## Disk layout (TFS)

One block = one sector = 729 words = 2187 trytes.

```
 block 0        boot block (<sys/boot.h>): magic 4782969; words 1..5
                the active kernel (start block, slot blocks, words,
                load address, entry); 6 the superblock's block;
                7 format (2); 8 active slot; 9 tries; 10 tries limit;
                11 generation; from 27 two slot records of 27 words
 1 .. 486       kernel slot A (raw words)
 487 .. 972     kernel slot B
 superblock     magic 1594325, total blocks, inodes, inode start,
                inode blocks, bitmap start, bitmap blocks, data start
 inode blocks   27 inodes of 27 words each per block (19683 inodes, 729
                blocks, by default: os/mkdisk.sh; 2187 before 0.1.0-rc.18;
                `tfs grow IMG N INODES` grows the table in place)
 bitmap         one tryte per block: 0 free, 1 used
 data blocks
```

Inode (27 words): `type, nlink, size, mode, uid, gid, mtime, rdev,
direct[16], indirect, double indirect, triple indirect`. `rdev` is a
device's `major * 81 + minor`. Types on disk: 1 directory, 2 file, 3
device, 4 FIFO (a named pipe, no blocks: "Named pipes"), 5 symlink, 6
socket (a unix-domain socket's name, no blocks; docs/NET.md). An indirect block holds 729 pointers, so
a file has 16 + 729 + 729^2 + 729^3 blocks at most (about 8.5 * 10^11
trytes; the disk is the real limit). One walk in fs.c (and tfscore.h)
serves every level: finding a block, freeing a tree, cutting a file
short. Inode 1 is the root directory. A directory entry is
261 trytes (87 words): inode number (one word) and a NUL-padded name of
up to 255 characters (NAME_MAX) in 258 trytes; entries may run over a
block's end. Every
directory has `.` and `..`. Programs read a directory's entries as they
are on the disk (readdir in libc).

The host tool `tfs` creates and fills images (`docs/TOOLCHAIN.md`);
`tfs grow IMG N` enlarges one, and `./trinix.sh --disk N` does it for
out/disk-trivm.img. Magic 1594325 is the third layout (0.1.0-rc.22: names of
up to 255 characters); 1594324, the second, had names of up to 23 in
27-tryte entries, and the kernel, tfs and fsck refuse it: trinix.sh and
the launcher keep such an image aside and make a new one (old disks
and old binaries are not carried over). Magic 1594323 was the first layout (17 direct blocks and
one indirect, 1.6M trytes a file); trinix.sh moves such an image aside
as out/disk-trivm.img.old and makes a new one.

**The binary TFS** (trinix on riscv64, docs/ARCH-PORT.md): the same
logical layout in bytes and 8-byte little-endian words, with its own
magic. A block is 4096 bytes (one constant: machine.h's `BWORDS` 512,
tools/tfscore.h's `BW` under `TFS8`), one sector of trivm's RV64 disk. Block 0 is
the same boot block as trivm's (<sys/boot.h>, in 8-byte words): kernel
slots A and B of 128 blocks each from block 1, holding the kernel's
ELF file in words, with their checksums, the active slot and the
tries; the superblock follows the slots (block 257; magic
`0x39534654`, "TFS9" on disk, then the same eight words and the clean
flag; "TFS8" was the layout with names of 23); inodes are the same 27 words (216 bytes, 18 to a block);
the bitmap is a byte per block; an indirect block holds 512 pointers;
a directory entry is 264 bytes (an inode number, 256 bytes of name; 33 words).
fs.c reads it unchanged through `WORD`, `BWORDS` and `BSIZE`. `tfs
mkfs8 IMG BLOCKS INODES [KERNEL.elf]` makes one (the kernel in slot A);
tfs recognises such an image by its first word and then does kernel
and boot (tools/tfsboot.h, as on trivm), mkdir, mknod, put (bytes as
they are), chmod, chown, cat, getb, ls, fsck and grow on it (tools/tfs8.c: the code of
tfscore.h, tfsck.h and tfsgrow.h compiled with `TFS8`, linked into tfs
beside the same headers compiled for trivm's TFS). /sbin/fsck on
riscv64 is tools/fsck.c built with the same layout.

### TFS root growth

At boot, a clean root TFS smaller than its block device grows to the
device's capacity. The kernel expands the bitmap in place and leaves
the inode table the same size. It copies any blocks in the way to free
space within the old geometry, then updates direct and indirect
pointers before writing the expanded bitmap. It flushes each stage
and publishes the larger geometry and clean flag in the superblock
last. It initializes the bitmap, and allocation zeros each newly
allocated block before use.

If the old root lacks space for the copies, growth is skipped and
the old geometry stays in use. If a boot is interrupted before the
superblock update, the next boot sees the old geometry and fsck can
reclaim unused copies or reservations. Growth can retry on the next
clean boot. With a persistent device the console reports growth once,
when the block count changes.

## Limits

No small fixed limits on descriptors and connections: each process has
RLIMIT_NOFILE, the system has tunables (sysctl), and the tables behind
them grow when they are needed.

- **RLIMIT_NOFILE** (os/kernel/fd.c), per process and shared by its
  threads. The soft limit starts at 256 and the hard limit at 65536
  (4096 on trivm). Fork and exec preserve both. `getrlimit`/`setrlimit` (`<sys/resource.h>`; system call 76,
  `rlimit(res, new, old)`, where new and old point to `{cur, max}` or
  are 0). The soft limit is at most the hard one (EINVAL); anyone may
  lower the hard limit, only root raise it, and never above `fs.nr_open`
  (EPERM; RLIM_INFINITY is above it). The soft limit is checked where a
  descriptor is handed out: open, dup, pipe, socket and accept fail with
  EMFILE beyond it, dup2 to a descriptor at or above it with EBADF,
  `fcntl(F_DUPFD)` from one with EINVAL. Descriptors already open above
  a lowered soft limit stay usable. `sysconf(_SC_OPEN_MAX)` and
  `getdtablesize()` give the soft limit, and poll() takes at most that
  many descriptors (EINVAL, as on Linux). `<sys/param.h>`'s NOFILE is
  the default, 256; `<sys/select.h>`'s FD_SETSIZE is 1024.
- **RLIMIT_CORE** is on or off: a soft limit of 0 turns the process's
  core dumps off, anything else on; the hard limit reads as unlimited.
  The other resources read as unlimited and setting them does nothing.
- **The descriptor table.** Its first 32 slots are inside the process's
  `struct tgroup`; a descriptor beyond them moves the table to frames
  (a file pointer and a char for FD_CLOEXEC per slot),
  which grow the same way and are freed when the process ends.
- **The kernel's tables** of open files, in-core inodes, pipes and
  sockets grow in chunks of frames (os/kernel/ktab.c) and never shrink
  or move, so pointers into them stay valid. `kernel.maxfiles` (default
  8192, at most 65536) caps the open files: beyond it open, pipe,
  socket and accept fail with ENFILE, except for root (as on Linux, so
  root can still raise it). Lowering it below `kernel.openfiles` only
  refuses new files. Inodes, pipes and sockets have no limit of their
  own (each is held by an open file); a pipe's buffer is a frame of its
  own, taken when the pipe is made.
- **TCP:** `net.inet4.tcp.max_conns` (default 8192, 1024 on trivm) and
  `net.core.somaxconn` (512), see docs/NET.md.
- `ulimit` in sh shows and sets them: `ulimit -n [N]`, `-Hn`, `-Sn`,
  `-c`, `-a` (as bash: without -H or -S a new value sets both).
- `/proc/<pid>/limits` shows them as Linux does.

## Kernel log, sysctl, statfs

- **Kernel log.** Everything the kernel prints (boot, crashes, core
  dumps, sysctl changes) also goes into a ring of the last 13122
  characters, each line stamped with the uptime. `/proc/kmsg` reads it,
  and so does `dmesg` (`-c` also clears it, `-C` only clears; root).
- **System log.** Enable it with `service syslogd enable` and start it
  with `service syslogd start`. The foreground daemon receives local
  datagrams at `/var/run/log` (`/dev/log` links to it) from any user. It appends UTC timestamps,
  numeric syslog priorities and messages to `/var/log/messages` (mode
  0600 on creation). Embedded control characters are replaced by spaces.
  The caller supplies the tag and priority. They do not authenticate a
  sender. Set `syslogd_flags="-o /path/to/log"` to change the destination.
  Put it in a directory controlled by the service administrator.
  The default threshold is `notice`. Set `-l info` to include HTTP
  access records or `-l warning` to keep warnings and more severe
  events. HTTP server errors use `err`; access records omit the query.
  The log rotates before a record would take it over 1000000 file
  units (trytes on trivm, bytes on riscv64), keeping four numbered
  archives, newest first. `-s SIZE` changes the limit (0 disables
  automatic rotation), and `-n COUNT` sets the retained generations
  from 1 to 9. Lowering the count leaves any older files for the
  administrator to remove. A single record may exceed the size limit.
  Send SIGUSR1 to the pid in `/var/run/syslogd.pid` to rotate on
  demand using the same archives. The sample `/etc/crontab` uses
  this for daily rotation. To use an external rotation tool, rename
  the active log and signal SIGHUP to reopen it. A failure leaves the
  old log open. SIGTERM stops the daemon: it removes its socket, then
  writes what was queued. At start it removes what a rotation cut
  short left behind (a `.syslog.XXXXXX` directory, an archive `.1`
  that is still the live log).
  `syslogd -c` checks whether the local socket accepts connections.
- libc sends one datagram per `syslog()` call; a full queue (at most
  64 datagrams) gets a few tries over 50 ms. Any user may send, so
  one who floods the queue can crowd out others' records (root's then
  go to the kernel log, below) or fill the archives. `openlog()` sets the
  ident and facility. `LOG_PID` adds the pid, `LOG_PERROR` copies
  to stderr and `LOG_CONS` attempts console output if delivery
  fails. `setlogmask()` filters at the caller by severity. A record
  from root (`login`, `su`) that syslogd does not take (it is not
  enabled, or not started yet) goes into the kernel log instead, so
  `dmesg` shows it. Other users' records never enter the kernel ring,
  where they could push out the kernel's own messages.
- **sysctl.** `/proc/sys/<group>/<name>`, where groups nest
  (`net.core.somaxconn` is `/proc/sys/net/core/somaxconn`), and the
  `sysctl` command (`sysctl -a`, `sysctl name`, `sysctl name=value`;
  os/kernel/sysctl.c has the table). A number out of range is EINVAL.
  Successful writes are recorded in dmesg. The command prints the
  resulting `NAME = VALUE` on stdout and prefixes errors with `sysctl:`.
  Writable by root:

  | name | meaning |
  |------|---------|
  | `kernel.hostname` | the host name (`hostname`, `sethostname`; set from /etc/hostname at boot) |
  | `kernel.core_dumps` | 0 turns core dumps off |
  | `kernel.core_pattern` | the core file name: `%p` pid, `%e` program, `%u` uid |
  | `kernel.printk_console` | 0 keeps kernel messages off the console (still logged) |
  | `kernel.heartbeat` | 0 turns the VisionFive 2 heartbeat LED off, 1 enables it (default). Controls an LED when the device tree supplies a supported GPIO. |
  | `kernel.panic` | seconds after a panic before a reboot; 0 stops instead (0..3600; 10 on a board, 0 in the emulator, which prints registers and a backtrace) |
  | `kernel.ctrlaltdel` | 1 (default): Ctrl-Alt-Del on a USB keyboard sends init SIGUSR2, its runlevel 6, the orderly reboot `reboot` asks for, once init has the handler; no bytes, no repeat. 0: the keys reach the terminal as ESC [ 3 ; 7 ~ (0..1) |
  | `kernel.bootok` | 1: the system is up (init writes it); a kernel slot on trial becomes good |
  | `kernel.maxfiles` | open files in the system at most (8192; 1..65536; "Limits") |
  | `fs.nr_open` | the most a hard RLIMIT_NOFILE may be (65536; 1..65536) |
  | `net.core.somaxconn` | listen()'s backlog at most (512; 1..65535) |
  | `net.inet4.ip.forwarding` | forward IPv4 packets between interfaces (0; 0..1; docs/NET.md) |
  | `net.inet4.tcp.max_conns` | TCP connections at most (8192, 1..65536 on byte machines, 1024, 1..2187 on trivm) |

  Read-only: `kernel.ostype/osrelease/version/pid_max/hz/bootargs`,
  `kernel.bootslot` (the kernel slot booted: A, B, or - on an old disk),
  `kernel.image_end` (where the running kernel's image ends, the "bss
  ..END" of its map: insmod refuses a map that is another kernel's),
  `kernel.openfiles` (open files now), `net.inet4.tcp.conns` (TCP
  connections now),
  `vm.page_size/pages/free_pages`, `fs.block_size/blocks/free_blocks/
  inodes/free_inodes`.
- **System calls.** 58 `klog(op, buf, n)`: 1 clears the log, 2
  appends a line; both are root's. 59 `statfs(path, st)`: five words, block size in
  trytes, data blocks, free blocks, inodes, free inodes; libc wraps it
  as `statvfs`, which `df` uses.

## Crashes and core dumps

A process killed by a fault, or by SIGQUIT, SIGILL, SIGABRT, SIGFPE or
SIGSEGV with the default action, leaves a core file named by
`kernel.core_pattern` (`core` in its working directory), or
`/tmp/core.<pid>` when that is not writable. The
console message names the file. The format is described in
`os/kernel/core.c`: registers, cause, fault value, the machine (header
word 37, 3^9 for trivm; word 75 on riscv64, whose registers include
f0..f31 and fcsr), program path and all writable pages.

`tdb` reads it (and refuses a core whose machine word is neither 0, as
in cores from before that word, nor trivm's):

| command | shows |
|---------|-------|
| `tdb [core [program]]` | signal, registers, a backtrace with symbols |
| `tdb core x ADDR\|SYMBOL [N]` | N words of memory |
| `tdb core sym ADDR\|SYMBOL` | the symbol at an address, or the reverse |
| `tdb core heap` | libc's free list |
| `tdb core find VALUE` | the addresses holding a word |

Symbols come from the table tld appends to every program (see
TOOLCHAIN.md). With `MALLOC_CHECK=1` in the environment, libc's
allocator checks itself: canaries after each block, freed blocks
poisoned and never reused, and the free list walked on every call. A
violation aborts, so it too leaves a core.

## /dev and /proc

`/dev` holds the following devices (devfs(4); the block devices are
registered by the drivers, so only what is there shows):

| device              | major | notes                                    |
|---------------------|-------|------------------------------------------|
| console, tty        | 1     |                                          |
| null                | 2     |                                          |
| zero                | 3     |                                          |
| random, urandom     | 4     | ChaCha20, seeded by the emulator, a board TRNG or firmware FDT (see random(4)); bytes 0..255 (random.c) |
| disk                | 5     | raw trytes, so block b starts at b·2187; only root may write |
| pty0..pty7          | 6     | pseudo-terminal masters (bytes)          |
| pts/0..pts/7        | 7     | their slaves (terminals)                 |
| tty                 | 8     | the caller's controlling terminal        |
| bpf                 | 9     | cloning packet capture, root only (bpf(4)) |
| mmcblk1p1           | 10    | a board's SD boot partition, raw, root only (bootfat(8)) |
| sda, nvme0n1, ...   | 12    | the raw disks and partitions drivers register (blkdev.c); root only |
| ttyv0..ttyv3        | 13    | the screen's terminals (vt(4))           |

`/dev/log` is devfs's link to syslogd's socket, not a device ("Kernel
log, sysctl, statfs").

`kinstall` uses `/dev/disk` to write a new kernel into a kernel slot
(see "Kernel slots A and B").

A USB keyboard is not a separate `/dev` node. On riscv64 the kernel
(unless `usb=0`) enumerates a memory-mapped xHCI controller behind PCIe, walks USB hubs
to a nesting depth of three, puts the first HID boot-protocol keyboard
in boot mode and polls its interrupt IN endpoint from the kernel tick.
Key presses feed the same console input queue as the UART; both can be
used at once. Every USB device found, keyboard or not, is kept in the
small boot-time table printed by `/proc/bus/usb`.

`/proc` is a directory on disk whose contents the kernel generates (see
`procfs.c`):

- in the style of Linux:
  - `cpuinfo` (word size, page size, FPU, measured MIPS, the boot
    BogoMIPS, the host CPU the emulator runs on; the machine's lines
    come from the architecture's mdev.c). Each hart samples its own
    retired instructions about once a second and excludes time waiting
    in the idle loop. Thousands of instructions per busy millisecond
    give MIPS. `cpu MIPS` is the most recent busy sample from any hart.
    SBI boards also report each hart's most recent sample as `hart MIPS`.
  - `meminfo` (in trytes);
  - `loadavg`, a 5-second exponential average as in Linux;
  - `stat`, where busy ticks are split into user and system by the
    CPU's instruction counters, because the kernel runs with IRQs off;
  - `interrupts`, `uptime`, `mounts`, `partitions`, `filesystems`,
    `devices`;
- `version` holds the release and the build id `#<commits> <hash>
  <date>` from `os/kernel/version.h`, which `make` generates from git
  (`+` marks uncommitted changes); libc `uname()` reads it;
- `self`, a symlink to the caller's pid;
- `bootinfo`, what the firmware handed over (see "Boot information");
- `bus/pci` and `bus/usb`, the riscv64 boot-time PCI function and USB
  device tables as the boot enumerated them (empty with `usb=0`). The
  first has `bdf`, `id`, `class` and assigned memory BARs; the second
  has the port path, speed, IDs, class, bound driver and product string.
  `lspci` and `lsusb` print their short forms;
- `<pid>/status`, `<pid>/cmdline`, `<pid>/limits` (as Linux's, for
  RLIMIT_CORE and RLIMIT_NOFILE), `<pid>/stat` with Linux's leading
  fields (the controlling-terminal index is field 7 and the process's
  start time in milliseconds since boot field 22), the `<pid>/cwd`
  symlink and `<pid>/fd/<n>` symlinks.

Virtual inode numbers start at 3¹³ and never touch the disk: 3¹³ +
pid·3¹¹ + kind, where kinds from 729 on are the descriptors (729 + n),
so every descriptor up to fs.nr_open's cap has one. A directory is read
from the entry at the offset asked for, so a long `fd/` lists whole.

## More system calls

| n  | call                         | n  | call                          |
|----|------------------------------|----|-------------------------------|
| 30 | link(old, new)               | 35 | sigaction(sig, handler, tramp)|
| 31 | symlink(target, path)        | 36 | sigreturn()                   |
| 32 | readlink(path, buf, n)       | 37 | alarm(sec)                    |
| 33 | lstat(path, st)              | 38 | pause()                       |
| 34 | time() → seconds since 1970  | 39 | poll(fds, n, timeout_ms)      |
| 61 | modalloc(trytes)             | 64 | socketcall(n, args)           |
| 62 | modload(&req)                | 63 | modunload(name)               |
| 71 | thread_create(pc, sp, ctid)  | 72 | thread_exit()                 |
| 73 | futex(addr, op, val, ms)     | 74 | gettid()                      |
| 75 | guard(va, on)                |    |                               |
| 90 | mmap(&args) → address        | 91 | munmap(addr, len)             |
| 92 | mprotect(addr, len, prot)    | 93 | sigmask(how, set) → old mask  |
| 94 | sigsuspend(mask)             | 95 | itimer(which, new, old)       |
| 96 | sched_yield()                | 97 | sigaction(sig, act, old)      |
| 98 | jail(&params) → jid ("Jails") | 99 | jail_attach(jid)             |
| 100 | jail_get(jid, next, &info) → jid | 101 | jail_remove(jid)          |
| 103 | read realtime into a timespec   | 104 | set realtime from a timespec or timeval |
| 102 | stat(path, st): lstat that follows a last symlink |  |               |
| 80 | mknod(path, mode, dev) ("Named pipes") | 81 | flock(fd, op) ("flock") |
| 82 | fsync(fd), −1: sync ("sync") |    |                               |

The power-off call (20) is `poweroff(code)` in libc: `shutdown` is the
socket call. socketcall carries every socket call, as on Linux/i386:
n = 1 socket, 2 bind, 3 connect, 4 listen, 5 accept, 6 getsockname,
7 getpeername, 11 sendto, 12 recvfrom, 13 shutdown, 14 setsockopt, with
up to six words of arguments at args (docs/NET.md). mmap (90) takes its six
arguments (addr, len, prot, flags, fd, off) the same way, as words in an
array ("Memory mappings").

Realtime starts from the machine's wall clock, or the Unix epoch on
the RV64 board path. The read-only `kernel.wallclock` sysctl reports
whether a wall clock supplied the initial value. The kernel anchors
realtime to the monotonic boot clock. A step replaces that anchor,
with a nanosecond field and millisecond advancement. Only root
outside a jail may step it. Filesystem timestamps and time(2) see
the new time, while monotonic clocks and kernel timeouts continue
from uptime. On x86-64 a step also sets the machine's RTC (as
shutdown does), so it lasts past a reboot; the board and the emulators
have no clock to write. `kernel.rtc_offset` (seconds, -86400..86400)
says how far the RTC is ahead of UTC when it keeps local time: setting
it moves the wall time read at boot by the change, and the RTC is
written back as UTC plus it (rc.conf's rtc_offset, the clock service).

`exec` takes `ARG_MAX` characters of argument and environment strings
(256 KiB on the binary machines, 3^11 trytes on trivm), in up to
`ARG_MAX`/16 arguments and 1024 environment strings, and maps the new
stack's first pages to fit them (a shell's `rm *` over 1500 files). It takes `envp` as its third argument and starts the program with
argc, argv and envp on the stack. Files beginning with `#!` run their
interpreter.

Signals:

- An action is a handler, a mask and flags (sigaction(2), call 97; the
  old call 35 sets a handler with SA_RESTART and SA_NODEFER). A handler
  runs on the user stack. Its frame is the saved trap frame, with the
  signal, its siginfo and a null context as the arguments, and `lr`
  points to the libc trampoline (`TRAP 36`). While it runs its signal
  (unless SA_NODEFER) and its mask are blocked too.
- A pending signal keeps its siginfo: SI_USER with the sender's pid and
  uid from kill, CLD_* with the child's pid and status for SIGCHLD,
  SI_KERNEL otherwise. A fault (SIGSEGV, SIGILL, SIGFPE) goes to a
  handler with the address and a code when there is one and the
  signal is not blocked; else it ends the process as before.
- A call that was waiting when a handler ran restarts with SA_RESTART
  and fails with EINTR without it; poll, pause, sigsuspend and the open
  of a named pipe fail with EINTR either way ("Named pipes"), msleep
  returns the ms left, and fork, execve and futex restart either way. SA_NOCLDSTOP keeps a stop or
  continue from sending SIGCHLD; SA_RESETHAND sets SIG_DFL as the
  handler is entered.
- Default actions terminate the process, except for SIGCHLD, SIGCONT and
  SIGWINCH, which are ignored, and the stop signals SIGSTOP, SIGTSTP,
  SIGTTIN and SIGTTOU, which stop it ("Job control").


Descriptors, sessions and ids (os/kernel/sysproc.c):

| n  | call                         | n  | call                          |
|----|------------------------------|----|-------------------------------|
| 65 | fcntl(fd, cmd, arg)          | 68 | setresuid(r, e, s)            |
| 66 | setsid()                     | 69 | setresgid(r, e, s)            |
| 67 | getsid(pid)                  | 70 | corelimit(on): RLIMIT_CORE on/off, -1 asks |
|    |                              | 76 | rlimit(res, new, old): getrlimit/setrlimit ("Limits") |
| 77 | chroot(path)                 | 78 | getpriority(which, who) → 20 - nice ("Priorities") |
|    |                              | 79 | setpriority(which, who, nice) |

- fcntl: `F_DUPFD`, `F_GETFD`/`F_SETFD` (`FD_CLOEXEC`: closed by exec;
  `O_CLOEXEC` at open), `F_GETFL`/`F_SETFL` (`O_NONBLOCK`, `O_APPEND`).
  `O_NONBLOCK` makes a read or write that would wait return EAGAIN, on
  pipes, terminals, ptys and sockets. `F_GETLK`/`F_SETLK`/`F_SETLKW`:
  record locks ("Record locks"). `F_CLOSEM` (10) closes every open
  descriptor numbered fd or higher, even above the descriptor limit.
  libc exposes it as closefrom(3).
- Every process has saved set-user and set-group ids (set by exec);
  `-1` leaves an id as it is, and a process that is not root may take
  only its real, effective or saved id. seteuid, setreuid and friends
  are libc over these. The kernel checks permissions with the effective
  gid alone. libc's getgroups reads /etc/group, and getgrouplist(3)
  queries memberships for a named account. initgroups has nothing to set.
- libc's `select()` is poll() underneath (a hangup counts as readable).
- init ignores signals it has no handler for.

### chroot

77 `chroot(path)`, root only (EPERM), path a directory (ENOTDIR). The
process's root is struct tgroup's `root` (0: the file system's), which
fork copies and exec keeps. fs.c's path lookup starts an absolute path
and an absolute symbolic link's target there, and takes `..` of it as
itself. The working directory stays; its path (`cwdpath`, text from
the root, for getcwd) loses its longest leading part that is the new
root (compared by inode, so either may be named through symbolic
links), or becomes `/` when the directory lies outside. procfs and the `/usr` base tree are seen
from the real root only.

### Jails

os/kernel/jail.c, as FreeBSD has them (jail(2), jail(8)). A jail is a
directory (struct prison's `root`), a name, a hostname and an IPv4
mode: the system's network (inherit) or no AF_INET (disable). A
process is in one through its struct tgroup's `jail`, and every thread
carries the jail's jid (`jid`, kept by a zombie too); fork keeps it,
nothing takes it out. A jail lives while it has processes, or with
persist until jail_remove, which sends SIGKILL to them. Calls 98-101,
root on the host only, so jails do not nest; jail_get also answers a
jailed caller about its own jail (gethostname reads the hostname so).

- **The tree:** jail and jail_attach set the process's root and working
  directory to the jail's directory, and refuse a process with a
  directory open (atbase could start a lookup there); namex_at stops `..` at the jail's
  root as at a chroot's, so a chroot inside the jail cannot climb out
  of it. A jail's root holds its own copy of the base (mkjail(8)): the
  base tree under /usr is the real root's only, and a copy keeps the
  jail's root from writing the host's programs.
- **Processes:** jail_sees(p) is true for the host and for p in the
  caller's jail. kill (single, group, -1), getpgid, getsid, the
  priorities and procinfo pass over the others; procfs, reached as
  `proc` in a jail's root, lists only the jail's pids, hides the kernel
  log, sysctl, partitions, devices, interrupts, modules and bootinfo,
  and its `..` is the jail's root; what it hides stays refused through
  a descriptor opened before entering (proc_read, proc_write), and no
  call changes /proc or its files (is_proc: mode, owner, times,
  rename, link, mkdir, truncate). A socket records the jail that made
  it, so netstat (SIOCGSOCKTAB) in a jail lists its own; F_GETLK names
  no holder outside; setpgid joins only an existing group of the
  caller's session (POSIX), so a jail's pty cannot signal a host
  group.
- **Root in a jail** is root for files but not for the machine:
  jailed() joins the uid 0 checks of modules, mknod of devices,
  opening the disk or the console, remount, power off, klog, interface
  flags and addresses and the routes, raw and ICMP sockets, sysctl
  writes, RLIMIT_NOFILE above
  the system's and the open-file reserve, lowering nice, and taking
  another session's terminal. A pty master records the jid that opened
  it; a jail opens only its own slaves.
- **Network:** inherit shares the system's addresses and ports; there
  are no jail addresses (one external address, 10.0.2.15).

The tools are jail(8) (parameters, or /etc/jail.conf), jls, jexec,
mkjail, and the service jail (jail_enable, jail_list) with rc.subr's
start_cmd and stop_cmd. `mkjail -n NAME` does it all at once: the tree
in /jails/NAME, a block in /etc/jail.conf, jail_enable (and jail_list,
when it names jails), and the jail started.

### Priorities

78 `getpriority(which, who)`, 79 `setpriority(which, who, nice)`
(sysproc.c): which 0 `PRIO_PROCESS` (a pid), 1 `PRIO_PGRP`, 2
`PRIO_USER` (a real uid), who 0 the caller's own. The nice value,
-20..19, is per process (struct tgroup's `nice`), copied by fork and
kept by exec. getpriority answers 20 minus the lowest value of the
matching processes (1..40, never an error's negative); libc's
getpriority and nice turn it back. setpriority takes the value into
-20..19 and sets it on every match whose uid or real uid is the
caller's effective uid (else EPERM); lowering a value is root's
(EACCES; libc's nice gives EPERM). No match: ESRCH.

schedule() (proc.c) stays round robin. When a thread is picked, its
`runafter` becomes the current tick plus (its nice value - the lowest
among the threads that can run) / 2; until then the scan passes over
it while another can run, and takes it when none can. With equal
values (and as long as no value other than 0 has been set,
`nice_any`) the order is exactly the plain round robin's. A spinner at
19 beside spinners at 0 gets about one tick in nine.

### Signal masks and timers

os/kernel/sigctl.c; libc's `<signal.h>`, `<sys/time.h>`, `<sched.h>`.

- **Masks** are per thread (struct proc's sigmask, a flag per signal),
  inherited by new threads, by fork and by exec. A signal word in user
  space has bit s for signal s (sigset_t); a negative one reads as two's
  complement. `sigmask(how, set)` (93): how 0 SIG_BLOCK, 1 SIG_UNBLOCK,
  2 SIG_SETMASK, and 3 returns the pending set (sigpending); otherwise
  it returns the old mask. SIGKILL and SIGSTOP are never blocked.
- A blocked signal stays pending: it is not delivered, it does not wake
  a sleeping thread, and blocking calls sleep on. A signal sent to a
  process goes to its leader unless the leader blocks it, then to the
  first thread that does not (signal.c sig_target). Pending signals
  stay pending over exec. Setting SIG_IGN (sigaction, 35) discards the
  signal where it is pending in the process, blocked or not; setting
  SIG_DFL does not, even for a signal whose default is to ignore it
  (libc reads a handler by setting SIG_DFL for a moment).
- **Handlers** run with the mask as it was when the signal was taken
  (the signal itself is not added: libc's siglongjmp is longjmp and
  would leave it blocked). The signal frame keeps that mask, and
  sigreturn (36) puts it back, so a change a handler makes to the mask
  lasts only until it returns.
- **sigsuspend(mask)** (94) sets the mask and sleeps until a handler
  is to run; then the old mask comes back, so the handler runs with it,
  and the call returns EINTR after the handler. Until then it restarts
  as other waits do: a signal that is ignored (or whose default is to
  ignore it), and a stop and the continue after it, leave it waiting.
  A signal already pending and unblocked by mask is taken at once.
  pause (38) is sigsuspend with the mask as it is.
- **itimer(which, new, old)** (95): ITIMER_REAL (0) only, else EINVAL;
  new and old are two words, the value and the interval in ms (new 0
  reads; a value of 0 stops it); either is taken as at most 10^12 ms
  (about 31 years), as is alarm()'s, so the due time never overflows. It is the thread's alarm: alarm()
  sets the same timer with no interval. The timer tick (10 ms) sends
  SIGALRM and reloads it by the interval; a tick that comes late skips
  the missed ones. Timers do not survive fork; they survive exec.
- **sched_yield()** (96) asks for the scheduler: the next runnable
  thread in round-robin order runs first.
