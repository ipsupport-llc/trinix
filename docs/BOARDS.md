# Trinix on RISC-V boards

## Install a release on the VisionFive 2

Use a VisionFive 2 v1.2A, a spare SD card and a 3.3 V USB-UART adapter.
If the board's SPI firmware is older than StarFive SDK v6.0.0, update
the SPI SPL and firmware payload before preparing the card. Use the
files from [StarFive SDK v6.0.0](https://github.com/starfive-tech/VisionFive2/releases/tag/JH7110_VF2_6.12_v6.0.0)
and follow [StarFive's SPI flash instructions](https://doc-en.rvspace.org/VisionFive2/Quick_Start_Guide/VisionFive2_SDK_QSG/spl_new.html).

### Prepare the SD card

Download `trinix-VERSION-visionfive2.tar.gz` from the [downloads page](https://trinixos.com/download/#boards),
verify it using the signed `SHA256SUMS` there, then extract it and work
in the extracted directory. The card needs an MBR partition table, a
256 MiB FAT32 first partition for `Image`, and a second primary
partition filling the rest of the card. The commands below erase the
selected card. Confirm the device name and unmount its volumes first.

On Linux, use `lsblk` to identify the card. Replace `/dev/sdX` and
its partition paths with the actual devices.

```sh
sudo parted --script /dev/sdX mklabel msdos \
  mkpart primary fat32 4MiB 260MiB mkpart primary 260MiB 100%
sudo mkfs.vfat -F 32 -n TRINIX /dev/sdX1
sudo mkdir -p /mnt/trinix-sd
sudo mount /dev/sdX1 /mnt/trinix-sd
sudo cp Image /mnt/trinix-sd/
sudo umount /mnt/trinix-sd
sudo dd if=root.img of=/dev/sdX2 bs=4M conv=fsync
sudo cmp -n "$(wc -c < root.img)" root.img /dev/sdX2
```

On macOS, use `diskutil list` and substitute the card number for `N`.
Unmount the whole card again after copying `Image`. The second
partition does not need a filesystem made by macOS.

```sh
diskutil unmountDisk /dev/diskN
diskutil partitionDisk /dev/diskN 2 MBR FAT32 TRINIX 256MiB FAT32 %noformat% R
diskutil mount /dev/diskNs1
cp Image /Volumes/TRINIX/
diskutil unmountDisk /dev/diskN
sudo dd if=root.img of=/dev/rdiskNs2 bs=4m
sync
sudo dd if=/dev/rdiskNs2 bs=4m count=48 | cmp - root.img
diskutil eject /dev/diskN
```

The 192 MiB image takes 48 reads. For a different image size, read
enough 4 MiB blocks to cover it and pipe through `head -c "$bytes"`
before `cmp`, with `bytes=$(stat -f %z root.img)`. A direct `cmp` on
`/dev/rdiskNs2` can fail with EIO because reads must be sector-aligned.
On either host, a successful comparison is silent. `kernel.map` is
already installed in the root image.

### Set up automatic boot

With the power off, connect the UART adapter's GND to header pin 6,
RX to pin 8 and TX to pin 10. Leave the adapter's power pin disconnected.
Open the serial terminal at 115200 baud, 8 data bits, no parity, 1 stop
bit and no flow control. Connect the gigabit port (GMAC0) to a network
with DHCP. Insert the card, select SPI flash boot, power on and interrupt
autoboot to get the `StarFive #` prompt. `mmc list` should show the
removable card as device 1. `part list mmc 1` shows the two partitions.

Save the existing `bootcmd` once, before replacing it. Enter these
commands at the prompt and leave each `setenv` on a single line.

```text
setenv trinix_old_bootcmd "${bootcmd}"
setenv net_init 'setenv ethrotate no; setenv ethact ethernet@16030000; setenv autoload no; dhcp'
setenv trinix_load 'mmc dev 1 && fatload mmc 1:1 0x40200000 ${trinix_image} && fdt move ${fdtcontroladdr} 0x4f000000 0x20000 && fdt addr 0x4f000000 && fdt set /chosen stdout-path /soc/serial@10000000:115200n8 && setenv bootargs root=mmcblk1p2 gmac=0 && booti 0x40200000 - 0x4f000000'
setenv trinix_pick 'setenv trinix_image Image; setenv trinix_trial; for trinix_g in 1 2 3 4 5 6 7 8 9 0; do if test -e mmc 1:1 TRIAL${trinix_g}; then setenv trinix_trial ${trinix_g}; fi; done; if test -n "${trinix_trial}"; then if test "${trinix_tried}" = "${trinix_trial}"; then setenv trinix_image Image.old; else setenv trinix_tried ${trinix_trial}; saveenv || setenv trinix_image Image.old; fi; fi'
setenv trinix_boot 'run trinix_pick; run trinix_load; setenv trinix_image Image.old; run trinix_load; setenv trinix_image Image; run trinix_load'
setenv bootcmd 'run net_init; run trinix_boot'
saveenv
boot
```

`trinix_load` boots the kernel file named by `trinix_image`;
`trinix_pick` chooses it, normally `Image`, and `trinix_boot` tries
that, then `Image.old`, then `Image`, until one loads and starts. The
loop variable has a name of its own (`trinix_g`) because U-Boot's shell
takes a saved variable of the same name before the loop's. A board set
up with older commands (looking for a file `TRIAL`) must have
`trinix_pick` and `trinix_boot` entered again before its first update:
the old ones do not see `TRIAL1` to `TRIAL9`. After a kernel update (below) the boot
partition holds a file `TRIAL1` to `TRIAL9`, numbered by the update.
U-Boot tries the new `Image` once, noting that number in its
environment (`trinix_tried`); if the boot does not settle the trial,
the next boot takes `Image.old`, and so does this one if the note
cannot be saved. A new update has a new number, so an old note never
stops it. A kernel that panics or traps reboots after `kernel.panic`
seconds (10 on a board), so a new kernel that fails comes back to the
old one by itself. One that hangs with its timer stopped is reset by
the watchdog (below) after some two minutes, and the next boot takes
`Image.old`; one that hangs before its first timer tick (for example
on a device tree it cannot use) needs a power cycle, which then takes
`Image.old`. U-Boot keeps one copy of its environment in SPI flash:
`saveenv` runs only on the first boot of each update.

For the optional heartbeat LED, copy Linux's
`jh7110-starfive-visionfive-2-v1.2a.dtb` from a v1.2A Linux boot
partition or kernel build to FAT. Then set `trinix_load` as follows
and use `saveenv` and `boot` again.

```text
setenv trinix_load 'mmc dev 1 && fatload mmc 1:1 0x40200000 ${trinix_image} && fatload mmc 1:1 0x4f000000 jh7110-starfive-visionfive-2-v1.2a.dtb && fdt addr 0x4f000000 && fdt resize 8192 && fdt set /chosen stdout-path /soc/serial@10000000:115200n8 && setenv bootargs root=mmcblk1p2 gmac=0 && booti 0x40200000 - 0x4f000000'
```

To use the old boot command once, interrupt autoboot and enter
`run trinix_old_bootcmd`. To restore it permanently, enter
`setenv bootcmd "${trinix_old_bootcmd}"`, `saveenv`, then `boot`.

For a repair shell, interrupt autoboot and edit `trinix_load` for
this boot only. Re-enter the corresponding `setenv trinix_load` line
with `setenv bootargs single root=mmcblk1p2 gmac=0` in it, then
enter `setenv trinix_image Image` and `run trinix_load` without saving
(`Image.old` boots the previous kernel). Single-user mode skips the
network and services. Run `init 3` to start them.

### First login and updates

On first boot the clean TFS root grows to fill the second partition.
Trinix runs DHCP, then SNTP sets the clock for HTTPS. At the serial
`login:` prompt, log in as `root` and set a password. To enable SSH
now and on subsequent boots, run the following.

```sh
passwd
service dropbear enable
service dropbear start
```

`pkg update`, `pkg install PACKAGE` and `sysupdate check` use the
signed HTTPS mirror at `https://mirror.trinixos.com/`. If the clock
setup failed, retry it with `service ntpdate onestart` once DHCP is up.

To update, run `sysupdate check`, then `sysupdate` as root, then
`reboot`. sysupdate writes the new base into the idle tree, then, with
bootfat(8), a file `TRIALn` naming the new kernel slot, and only then
the new kernel as `Image` (the previous one stays as `Image.old`). The
next boot tries the new kernel; at boot the kernel picks the base tree
whose build matches the `Image` U-Boot loaded (`kernel.bootslot`), and
the bootfat service settles the trial: in the new slot the update stays
and `TRIALn` goes once the system is up (`kernel.bootok`), so a new
kernel that fails later in that boot is not tried again; in any other (the new kernel did not start and
U-Boot took `Image.old`) it puts the running kernel back as `Image`,
makes its slot the active one again (`kinstall -r`) and removes
`TRIALn`, so a later sysupdate works as before. Local files and
packages stay throughout; the SD card never leaves the board. `bootfat
ls` shows the boot partition, and `bootfat get`, `put` and `rm` work on
its files (a device tree, for example).

sysupdate checks the boot partition and that the base set carries the
board's `Image` before it changes a kernel slot, and stops with nothing
changed when either is missing; then copy `Image` from the matching
release archive to the FAT partition by hand, keeping the previous one
as `Image.old`. If writing `TRIALn` fails, it makes the running slot
active again; if writing `Image` fails after that, the next boot
settles it like any trial.

## Developer builds

The standard SBI boot enters the kernel in S mode with paging off,
the hardware hart ID in `a0` and a flattened device tree in `a1`.
By default, Trinix mounts a writable binary TFS initrd as its root
disk. Those changes last until the next boot. On VisionFive 2, Trinix
can use an SD card partition as its persistent root disk.

The Linux RISC-V `Image` header specifies a load offset of 2 MiB.
QEMU virt and the VisionFive 2 link the same kernel objects at
`0x80200000` and `0x40200000`, respectively. The static linker emits
absolute pointers in the kernel's data, so each RAM base needs its own
link. The kernel checks the load address against the FDT memory bank.
See the [RISC-V Image header specification](https://docs.kernel.org/arch/riscv/boot-image-header.html).

### QEMU virt

Build the host tools, then build the Image and RAM disk.

```sh
make toolchain
make rv64virt
```

The files are `out/riscv64/virt/Image` and `out/riscv64/virt/root.img`.
Pass the path to your OpenSBI `fw_dynamic.bin` in place of the example
path. Homebrew installs it under `/opt/homebrew/share/qemu`. The
`rv64virt` suite in `tests/rv64/virt` also checks the usual Linux paths.

```sh
qemu-system-riscv64 -M virt -m 512M -smp 4 -nographic \
  -bios /opt/homebrew/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin \
  -kernel out/riscv64/virt/Image -initrd out/riscv64/virt/root.img \
  -append single
```

Add `-cpu rv64,sstc=false` to use SBI TIME. The base command uses Sstc
when the CPU advertises it. `shutdown 0` powers off QEMU.

### StarFive VisionFive 2 v1.2A

The 4 GiB JH7110 board starts RAM at `0x40000000`. Trinix uses the
four U74 application harts and skips the S7 monitor core (hart 0),
including with older StarFive trees that mark the S7 enabled.
The timebase is 4 MHz and the U74 uses SBI TIME. The FDT describes
UART0 at `0x10000000` with 32-bit register accesses, a register shift
of 2 and PLIC source 32. The PLIC at `0x0c000000` routes that source
to the supervisor context of the boot hart. UART0 uses the firmware's
pin and clock setup. When the FDT exposes a clock rate directly or
through a fixed-clock node, Trinix programs the divisor for 115200
baud. With the board's clock controller in the tree, Trinix keeps the
divisor set by U-Boot. See the [Linux v1.2A tree](https://raw.githubusercontent.com/torvalds/linux/master/arch/riscv/boot/dts/starfive/jh7110-starfive-visionfive-2-v1.2a.dts),
[common board DTSI](https://code.googlesource.com/linux/torvalds/linux/+/b8c60e8fc6f755c2cdf7164931afdbfa670c6646/arch/riscv/boot/dts/starfive/jh7110-starfive-visionfive-2.dtsi),
[JH7110 DTSI](https://raw.githubusercontent.com/torvalds/linux/master/arch/riscv/boot/dts/starfive/jh7110.dtsi)
and [StarFive U-Boot JH7110 DTSI](https://raw.githubusercontent.com/starfive-tech/u-boot/JH7110_VisionFive2_devel/arch/riscv/dts/jh7110.dtsi).

1. Run `make toolchain` and `make visionfive2`. Copy `Image` and
   `root.img` from `out/riscv64/visionfive2/` to the first FAT
   partition of an SD card. `kernel.map` is also in the build directory
   and is already installed inside `root.img`.
   This build uses the local development package key when installed
   from `make pkgmirror TARGET=riscv64`. It points at the emulator's
   HTTP mirror on port 8180, with `mirror.trinixos.com` aliased to
   `10.0.2.2` in `/etc/hosts`. See the LAN mirror setup below for
   using packages on a physical board with a developer image.
2. With the board powered off, connect a 3.3 V USB-UART adapter to the
   40-pin header. Connect board pin 6 (GND) to adapter GND, pin 8
   (board TX) to adapter RX, and pin 10 (board RX) to adapter TX.
   Leave the adapter's power pin disconnected. Open the terminal at
   115200 baud, 8 data bits, no parity, 1 stop bit and no flow control.
   See the [serial wiring guide](https://ubuntu.com/hardware/docs/boards/how-to/ubuntu_supported/starfive-visionfive-2/).
3. Insert the SD card, select SPI flash boot and power on. Interrupt
   autoboot on the UART to get the U-Boot prompt. The board's SPI
   flash supplies SPL, OpenSBI and U-Boot. Use `mmc list` to identify
   the SD controller. The example uses SD device 1, partition 1.
   See the [U-Boot board guide](https://docs.u-boot.org/en/stable/board/starfive/visionfive2.html).
4. Run these commands, checking that each load succeeds before
   continuing. The FDT at `fdtcontroladdr` is U-Boot's board tree.
   Copy it to a writable buffer for U-Boot's boot fixups. Check that
   `fdt print /chosen` shows UART0 as `stdout-path` and that the
   tree describes RAM at `0x40000000`.

   ```text
   mmc dev 1
   fatload mmc 1:1 0x40200000 Image
   fatload mmc 1:1 0x50000000 root.img
   setenv rdsize ${filesize}
   fdt move ${fdtcontroladdr} 0x4f000000 0x20000
   fdt addr 0x4f000000
   fdt print /chosen
   setenv bootargs single
   booti 0x40200000 0x50000000:${rdsize} 0x4f000000
   ```

   `booti` passes the byte count saved from the RAM disk load and
   updates `linux,initrd-start` and `linux,initrd-end` in `/chosen`.
   If the control tree lacks `stdout-path`, set it on the copy with
   `fdt set /chosen stdout-path /soc/serial@10000000:115200n8`. Use
   `fdt mknode / chosen` first if `/chosen` is absent. A distro
   DTB for VisionFive 2 v1.2A can also be loaded from the FAT partition
   into `0x4f000000` in place of the `fdt move` command.
5. Expect U-Boot's `Starting kernel ...`, the Trinix banner, the root
   mount and a `root@trinix` prompt. The first RAM disk boot on a v1.2A
   brought up four U74 harts, 4 GiB of RAM, SBI TIME, the UART via PLIC
   and a shell. On the new Image, check `cat /proc/cpuinfo` for logical
   processors 0 through 3, an FDT model such as `sifive,u74-mc` for each
   and the console route. Inspect `dmesg | grep 'random:'` for the
   JH7110 TRNG seed and `od -An -tx1 -N32 /dev/urandom` for a sample
   read. The instruction count depends on supervisor counter access.

### Reboot, power-off and heartbeat

`reboot` flushes the root disk, arms the JH7110 watchdog and asks
OpenSBI for an SBI SRST warm reboot, then a cold reboot if warm
returns. StarFive's PMIC reset driver implements cold reboot and
shutdown. A firmware call that stalls leaves the watchdog about a
second to reset the SoC. If both calls return, the kernel sets the
watchdog to its shortest timeout. Without SRST it uses the shortest
timeout immediately. The watchdog and its system clock controller
come from the device tree. The vendor U-Boot watchdog compatible
`starfive,dskit-wdt` is also recognized.
While the system runs, the same watchdog guards it: the kernel starts
it on its first timer tick with a count of 60 seconds and reloads it
every second from that tick. The JH7110 resets on the second
expiration, so a kernel whose tick stops for some two minutes (a hang
with interrupts off) resets the board; if that was a new kernel on
trial, U-Boot then boots `Image.old`. A hang before the first tick (in
U-Boot or the kernel's first moments) is not covered, and `poweroff`
and `halt` stop the watchdog. `sysctl kernel.watchdog=0` stops it,
`=1` starts it again on the next tick.
[OpenSBI JH7110 reset driver](https://github.com/riscv-software-src/opensbi/blob/master/platform/generic/starfive/jh7110.c),
[Linux watchdog driver](https://codebrowser.dev/linux/linux/drivers/watchdog/starfive-wdt.c.html)

`poweroff` and `halt` flush the disk, turn off the heartbeat, park the
other kernel harts and ask OpenSBI to turn off the board through the
AXP15060 PMIC. Before either shutdown or reboot, the kernel enables
the I2C5 APB clock and releases its reset when the tree describes those
connections to SYSCRG. This recognizes the vendor and Linux bindings.
The Linux tree routes I2C5 through GPIO 19 (SCL) and 20 (SDA). The
kernel uses the pin routing left by the boot firmware, which uses the
same bus for the board EEPROM. OpenSBI owns the PMIC transaction.
[StarFive SDK v6.0.0](https://github.com/starfive-tech/VisionFive2/tree/JH7110_VF2_6.12_v6.0.0),
[Linux I2C5 clock and reset](https://github.com/starfive-tech/linux/blob/4cecf169f38eb94b40e307f5f870055e4d9d64f1/arch/riscv/boot/dts/starfive/jh7110.dtsi#L791),
[Linux board pinctrl](https://github.com/starfive-tech/linux/blob/4cecf169f38eb94b40e307f5f870055e4d9d64f1/arch/riscv/boot/dts/starfive/jh7110-common.dtsi#L415)

A successful power-off does not return to the kernel. If SRST is
unavailable or returns from shutdown, the serial console says
firmware could not power off and the board can be unplugged. The
calling hart then parks. Power-off leaves the watchdog alone. A
firmware error followed by U-Boot SPL is a reset. Check that the
board powers down and stays down when testing shutdown.

The UART buffers input while the kernel transmits console output
and while the tty has a line ready. Use an ANSI terminal set to
80 columns for a plain serial link, which does not report its window
size to the shell.

The kernel uses the first enabled `gpio-leds` child with a
`linux,default-trigger` or `function` of `heartbeat` whose GPIO
controller is the JH7110 AON pin controller. Use a DTB with that
description if the U-Boot control tree lacks it. The kernel uses the
pin and polarity from `gpios`. The LED flashes twice for 70 ms each
cycle. The pause shortens as the one-minute load average rises.
`sysctl kernel.heartbeat=0` turns it off immediately.
`sysctl kernel.heartbeat=1` starts it again on the next timer tick.
It starts enabled at boot.
[Linux heartbeat timing](https://codebrowser.dev/linux/linux/drivers/leds/trigger/ledtrig-heartbeat.c.html),
[Linux AON GPIO driver](https://codebrowser.dev/linux/linux/drivers/pinctrl/starfive/pinctrl-starfive-jh7110-aon.c.html)

### Persistent root on the SD card

Use an MBR partition table with a FAT first partition for `Image`
and a primary second partition for the raw TFS image. The following
example repartitions a spare SD card on Linux. Identify the card with
`lsblk`, unmount its partitions, and replace `/dev/sdX` and the two
partition paths with the actual devices before running the commands.

```sh
V=out/riscv64/visionfive2
sudo parted --script /dev/sdX mklabel msdos \
  mkpart primary fat32 4MiB 260MiB mkpart primary 260MiB 100%
sudo mkfs.vfat -F 32 /dev/sdX1
sudo dd if="$V/root.img" of=/dev/sdX2 bs=4M conv=fsync
sudo mkdir -p /mnt/trinix-sd
sudo mount /dev/sdX1 /mnt/trinix-sd
sudo cp "$V/Image" "$V/root.img" /mnt/trinix-sd/
sync
sudo umount /mnt/trinix-sd
```

On macOS, raw-device reads must be sector-aligned. A direct
`cmp root.img /dev/rdiskNs2` can fail with EIO. Unmount the card and
use 4 MiB reads, replacing `N` in the device name with the card
number. The 192 MiB image takes 48 reads.

```sh
sudo dd if=/dev/rdiskNs2 bs=4m count=48 | cmp - "$V/root.img"
```

For a different image size, use enough 4 MiB reads to cover the image.
If the last block is partial in the image, put `head -c "$bytes"`
before `cmp`, where `bytes=$(stat -f %z "$V/root.img")`.

The FAT copy of `root.img` is for the optional RAM disk procedure
above. The TFS disk starts at the first sector of partition 2. The
partition must be at least as large as the image. Keep the FAT
partition unmounted on the host before moving the card to the board.

On the first boot with a clean TFS, the kernel grows it to the size of
the partition and logs the old and new block counts. It keeps the inode
count and existing files. The kernel also grows an undersized TFS on a
larger RAM disk. See [TFS root growth](OS.md#tfs-root-growth).

Follow the same serial and SPI boot setup. After interrupting autoboot,
select the removable SD card in U-Boot. Loading `Image` from the card
also leaves the SDIO clock, reset, power and pinmux configured. The
example uses U-Boot device 1.

```text
mmc list
mmc dev 1
part list mmc 1
fatload mmc 1:1 0x40200000 Image
fdt move ${fdtcontroladdr} 0x4f000000 0x20000
fdt addr 0x4f000000
fdt print /chosen
setenv bootargs 'single root=mmcblk1p2'
booti 0x40200000 - 0x4f000000
```

Apply the same `stdout-path` fixup as for the RAM disk if required.
The kernel's `mmcblk1` names the board's SDIO1 socket, independent of
U-Boot's device number. It accepts `root=mmcblk1p1` through
`root=mmcblk1p4` for primary MBR partitions. With no `root=` argument
or with `root=ramdisk`, load the initrd using the RAM disk steps.
With a requested SD root, card, partition or mount failure stops the
boot with an error on the console.

At the shell, check `dmesg | grep 'root disk:'` for `mmcblk1p2`
and write a file. After clean shutdown, boot the same way and read it
back.

```sh
echo 'VisionFive 2 SD root' >/root/sd-proof
sync
shutdown 0
# After powering up and repeating the SD boot commands:
cat /root/sd-proof
```

The driver reinitializes SD cards at 3.3 V in default-speed mode,
using four data lines when the tree declares them. It transfers the
eight sectors in each TFS block with CMD18 (read) or CMD25 (write),
then sends CMD12. A write now uses one data command, one stop command
and one final programming wait per TFS block. It previously used
eight CMD24 commands and eight programming waits. The wait includes
checking the card's status with CMD13. The card can still hold DAT0
busy between blocks. A confirmed illegal-command status switches that
direction to single sectors for the rest of the boot. The driver
omits the optional ACMD23 pre-erase hint. [SD Physical Layer Simplified Specification](https://www.sdcard.org/cms/wp-content/themes/sdcard-org/dl.php?f=Part1_Physical_Layer_Simplified_Specification_Ver7.10.pdf)

By default the SD root is polled (`SD root: polled FIFO`); the boot
argument `sdirq=1` turns on the interrupt-driven path below for
testing. With the FIFO count fixed it reads and writes the raw
partition under load without errors, but a file workload on the root
(a large file built with cat) still hangs the system, which is not
found yet. With `sdirq=1` the boot log reports `SD root: PLIC IRQ` when the kernel can use the
SDIO1 interrupt declared by the device tree. During normal I/O the
request sleeps while waiting for command completion, FIFO service,
data completion or an error. The controller reports DAT0 busy in its
status register, so the kernel rechecks it on a short timer while the
caller sleeps. Console and network interrupts can run during both
waits. Early boot and configurations without a usable interrupt use
polling. The FIFO count the controller reports is trusted over the
device tree's `fifo-depth`: the JH7110's FIFO is deeper than the 32
words its tree declares, and a read that slept until the watermark
interrupt finds more queued (rc.39 took that for an error). The driver uses the 32-bit FIFO and handles SD/SDHC/SDXC with
primary MBR entries. IDMAC, eMMC, GPT and high-speed voltage switching
are outside this path.

To check the change, boot the same SD card with the old and new
kernels. From another machine on the LAN, run `ping <board-ip>`.
On the board run this workload with each kernel and record the write
rate reported by `dd` and the ping RTTs and losses while it runs.

```sh
dd if=/dev/zero of=/root/big bs=64k count=200; sync
```

Compare idle RTT with RTT during the write and look for gaps followed
by bursts of replies. An open SSH session should also stay responsive.
Remove `/root/big` before repeating the workload on the same card so
both runs include file allocation.

Additional QEMU checks booted a virt link using RAM at `0xc0000000`,
mounted an initrd above 4 GiB, and reached a shell over a shift-2,
32-bit-access 16550 on the Xiangshan Kunminghu machine in polled mode.
The v1.2A has booted from the SD root, preserved files across a power
cycle, seeded from the TRNG and reported instruction and cycle counts.
The board has passed gateway, public IPv4 and DNS pings with the
polled GMAC driver. Interrupt latency and automatic configuration
still need board tests.
The suite in `tests/rv64/sd` runs the driver against a controller
register model and on QEMU virt checks that a second process can read
and write the console while an injected SD write is pending.

### Ethernet

Use `make visionfive2` to build the Image, matching kernel map and
root image. The root image includes inet4, gmac, dhclient and the
startup files. To keep an existing SD root, install the base files
from the same build on a clean, unmounted TFS partition. Use the
device name verified with `lsblk` and copy the new `Image` to FAT as
above.

```sh
sudo env MACHINE=riscv64 sh os/install.sh /dev/sdX2
sudo out/tfs put /dev/sdX2 out/riscv64/visionfive2/kernel.map /boot/kernel.map
sudo out/tfs put /dev/sdX2 out/riscv64/visionfive2/kernel.map /usr/lib/visionfive2.map
sync
```

The installer replaces the old stock /etc/rc.net and keeps local
edits. To use the new startup logic with an edited script, source
/etc/defaults/rc.net from it and move interface settings to
/etc/rc.conf.

The v1.2A uses a YT8531C on GMAC0 (RGMII, gigabit) and a YT8512C on
GMAC1 (RMII, 10/100). Each has its own MDIO bus. The Linux board tree
describes PHY address 0 on both buses and the v1.2A override sets GMAC0's
RX and TX delays to 1900 and 1350 ps. The driver uses the selected
node's PHY handle or probes the older control tree's bus for a Motorcomm
PHY. [v1.2A DT](https://raw.githubusercontent.com/torvalds/linux/master/arch/riscv/boot/dts/starfive/jh7110-starfive-visionfive-2-v1.2a.dts),
[board schematic](https://doc.rvspace.org/VisionFive2/PDF/SCH_RV002_V1.2A_20221216.pdf)

Connect GMAC0 to a switch with a DHCP service. At the U-Boot prompt
select the gigabit interface and run DHCP before loading the Image.
Use the device names that U-Boot prints if they differ. Keep the link
connected at the same speed through boot. Trinix restores the MAC's
clock gates and resets after U-Boot closes the interface. It uses the
firmware's pinmux, clock parents, transmit rate and PHY delays.

```text
setenv net_init 'setenv ethrotate no; setenv ethact ethernet@16030000; setenv autoload no; dhcp'
setenv vf2_load 'mmc dev 1 && fatload mmc 1:1 0x40200000 Image && fatload mmc 1:1 0x4f000000 vf2.dtb && fdt addr 0x4f000000 && fdt resize 8192 && fdt set /chosen stdout-path /soc/serial@10000000:115200n8'
setenv trinix_boot 'run vf2_load && setenv bootargs root=mmcblk1p2 gmac=0 && booti 0x40200000 - 0x4f000000'
run net_init
run trinix_boot
```

This uses `vf2.dtb` on the FAT partition. For the firmware's control
tree, replace the DTB's `fatload` in `vf2_load` with
`fdt move ${fdtcontroladdr} 0x4f000000 0x20000`.

Check that DHCP succeeded on `ethernet@16030000`. Apply the UART fixup
from the SD procedure if needed. The MAC comes from the selected
node's `local-mac-address` or `mac-address`. U-Boot normally fixes up
the MAC on the kernel's FDT at boot. If no MAC is passed, explicitly
set `local-mac-address` with `fdt set /soc/ethernet@16030000 local-mac-address [aa bb cc dd ee ff]`,
using the six bytes of `ethaddr`. For GMAC1, use `ethernet@16040000`,
`eth1addr` and `gmac=1` with a firmware and kernel tree that describe
GMAC1 as RMII. The selected port appears as eth0 in either case.

For the DHCP boot, `ifconfig_eth0="DHCP"` in /etc/rc.conf explicitly
selects DHCP. It also runs by default when no static settings were
given. /etc/rc.net loads inet4 and gmac, and dhclient supplies the
address, route and resolver. For a firmware-provided static setup,
remove the DHCP line with `sysrc -x ifconfig_eth0` and use:

```text
setenv trinix_boot 'run vf2_load && setenv bootargs root=mmcblk1p2 gmac=0 ip=${ipaddr}::${gatewayip}:${netmask}::eth0:off dns=${dnsip} && booti 0x40200000 - 0x4f000000'
run net_init
printenv ipaddr gatewayip netmask dnsip
run trinix_boot
```

The single quotes defer expansion until `run trinix_boot`. A local
static setup can also use `ifconfig_eth0="inet ADDRESS netmask MASK up"`
and `defaultrouter="GATEWAY"` in /etc/rc.conf, with DNS in
/etc/resolv.conf. Use `single root=mmcblk1p2 gmac=0` for a local
repair shell. Single-user boot skips network and service startup so
repair does not depend on or expose the system to the LAN. Run
`init 3` from that shell to start multi-user services.

After multi-user login, check the PLIC interrupt and link in dmesg,
then check the address and gateway. The StarFive tree describes
GMAC0's MAC interrupt as source 7. A tree with no MAC interrupt uses
polling. [StarFive Ethernet device tree](https://doc-en.rvspace.org/VisionFive2/PG_Ethernet/JH7110_SDK/device_driver_config_ethernet.html)

```sh
dmesg | grep -E 'gmac:|heartbeat:|watchdog:|dhclient'
ifconfig eth0
route
cat /etc/resolv.conf
ping -c 20 "$(route | awk '/^default / { print $2 }')"
ping -c 3 1.1.1.1
ping -c 3 example.com
```

To enable SSH, set a root password and use `service dropbear enable`
and `service dropbear start`. Before `pkg update`, set /etc/pkg.conf
to a reachable signed mirror for this image and remove any matching
stale alias from /etc/hosts. A LAN HTTP mirror with the matching
signing key works without a board wall clock. HTTPS needs correct
time. The ntpdate service runs after network setup and uses
`ntpdate_servers` in /etc/rc.conf when set. Use
`service ntpdate onestart` to retry, or set UTC as root with
`date -s "YYYY-MM-DD HH:MM:SS"`.
See [package mirrors](PKG.md).

For a development test, run `make pkgmirror TARGET=riscv64` on the
build host and serve it with
`python3 -m http.server 8180 --directory out/mirror`. On Trinix,
use the build host's LAN IP in `/etc/pkg.conf`, for example
`mirror http://192.168.1.20:8180/`. If the SD root lacks
`/usr/share/pkg/keys/dev.pub`, install the build host's
`out/pkg-key.pub` there using `out/tfs put` before boot.

The driver polls one RX queue and uses one TX queue. It gives each
descriptor and buffer its own 64-byte cache lines, with explicit
writeback and invalidation through the SiFive CCACHE Flush64 register.
The shared helper in `os/kernel/arch/riscv64/dma.h` takes physical
addresses and fences the flushes. A device and the CPU avoid writing
the same cache line concurrently. The host suite in `tests/rv64/gmac`
checks MDIO, link detection, cache ordering, descriptor ownership,
ring wrap, and TX and reset timeout paths. Electrical link, DMA
coherency, and traffic require the physical board.
[Linux CCACHE driver](https://raw.githubusercontent.com/torvalds/linux/master/drivers/cache/sifive_ccache.c),
[StarFive MAC glue](https://raw.githubusercontent.com/torvalds/linux/master/drivers/net/ethernet/stmicro/stmmac/dwmac-starfive.c)

## Kernel details

The kernel selects the FDT memory bank containing the Image and
keeps the existing frame allocator ceiling. It reserves the initrd,
the FDT itself, its reservation list and static `/reserved-memory`
ranges before allocating frames. The RAM disk transfers ordinary
memory, so its flush completes without a hardware write. The firmware
path has no wall-clock time. The kernel seeds ChaCha20 from JH7110
TRNG output, a firmware FDT seed, or both. It uses the tree's register
ranges and clock/reset specifiers for the TRNG, including the legacy
StarFive control tree. Its clock gates are enabled and its shared
reset deasserted before the first polled reseed. See random(4) for
which seeds the kernel accepts.

The boot hart takes logical CPU 0. SBI HSM and IPI use the FDT hardware
IDs for the other logical CPUs. The timer chooses Sstc per hart
from `riscv,isa-extensions` or `riscv,isa`. When Sstc is absent it uses
SBI TIME with `timebase-frequency`. SBI RFENCE invalidates translations
on remote harts before reclaimed frames can be used again.
`fence.i` on the Image entry, address-space load and module load
synchronizes the instruction stream with code written to memory.
On boards the UART, PLIC, TRNG and selected SD controller use
supervisor-only virtual mappings.
UART input polls at timer ticks if the tree has no usable PLIC route.
