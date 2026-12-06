# Trinix on RISC-V boards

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

## QEMU virt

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

## StarFive VisionFive 2 v1.2A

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
[OpenSBI JH7110 reset driver](https://github.com/riscv-software-src/opensbi/blob/master/platform/generic/starfive/jh7110.c),
[Linux watchdog driver](https://codebrowser.dev/linux/linux/drivers/watchdog/starfive-wdt.c.html)

`poweroff` and `halt` flush the disk, turn off the heartbeat, park the
other kernel harts and ask OpenSBI to turn off the board through the
AXP15060 PMIC. The serial console says the board can be unplugged if
power stays on. It gives that instruction before entering firmware
because StarFive's PMIC driver can stay there after reporting an I2C
error. If SRST returns, the kernel reports that power-off failed and
parks the calling hart too. Power-off leaves the watchdog alone.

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
using four data lines when the tree declares them. It uses single
512-byte commands and polled 32-bit FIFO access. A TFS block spans
eight sectors. Writes wait for the card to finish programming and
the flush checks card readiness. The driver targets the removable
SD socket, with primary MBR entries and SD or SDHC/SDXC cards.
It leaves DMA, eMMC, GPT and high-speed voltage switching out of
this path.

Additional QEMU checks booted a virt link using RAM at `0xc0000000`,
mounted an initrd above 4 GiB, and reached a shell over a shift-2,
32-bit-access 16550 on the Xiangshan Kunminghu machine in polled mode.
The v1.2A has booted from the SD root, preserved files across a power
cycle, seeded from the TRNG and reported instruction and cycle counts.
The new root growth, busy MIPS and Ethernet still need board tests.
The host suite in `tests/rv64/sd` runs the SD driver against a controller
register model.

### Ethernet

For an existing SD root, install the matching Image map and GMAC
module into the clean, unmounted TFS partition. On a Linux host, use
the device name verified with `lsblk`. Copy the new `Image` to the FAT
partition as above. Keep the existing TFS and its files.

```sh
sudo out/tfs put /dev/sdX2 out/riscv64/visionfive2/kernel.map /boot/kernel.map
sudo out/tfs put /dev/sdX2 out/riscv64/modules/gmac.o /lib/modules/gmac.o
sync
```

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
setenv ethrotate no
setenv ethact ethernet@16030000
setenv autoload no
dhcp
printenv ethaddr
mmc dev 1
fatload mmc 1:1 0x40200000 Image
fdt move ${fdtcontroladdr} 0x4f000000 0x20000
fdt addr 0x4f000000
fdt print /chosen
fdt print /soc/ethernet@16030000
setenv bootargs 'single root=mmcblk1p2 gmac=0'
booti 0x40200000 - 0x4f000000
```

Check that DHCP succeeded on `ethernet@16030000`. Apply the UART fixup
from the SD procedure if needed. The MAC comes from the selected
node's `local-mac-address` or `mac-address`. U-Boot normally fixes up
the MAC on the kernel's FDT at boot. If no MAC is passed, explicitly
set `local-mac-address` with `fdt set /soc/ethernet@16030000 local-mac-address [aa bb cc dd ee ff]`,
using the six bytes of `ethaddr`. For GMAC1, use `ethernet@16040000`,
`eth1addr` and `gmac=1` with a firmware and kernel tree that describe
GMAC1 as RMII. The selected port appears as eth0 in either case.

At the Trinix single-user prompt, load the modules and assign an unused
address on the LAN. The example assumes a 192.168.1.0/24 network and a
router at 192.168.1.1 that also answers DNS. Substitute the LAN's own
address, netmask, gateway and DNS server.

```sh
insmod inet4
insmod gmac
dmesg | grep 'gmac:'
ifconfig eth0 192.168.1.50 netmask 255.255.255.0 up
route add default 192.168.1.1
printf 'nameserver 192.168.1.1\n' >/etc/resolv.conf
ifconfig eth0
ping -c 3 192.168.1.1
pkg update
passwd root
service dropbear enable
service dropbear start
```

From another machine on the LAN, run `ssh root@192.168.1.50`. The
development image's package URL and host aliases normally point at
the emulator's mirror. Before `pkg update`, set `/etc/pkg.conf` to a
reachable signed mirror for this image and remove any matching stale
alias from `/etc/hosts`. A LAN HTTP mirror with the matching signing
key works without a board wall clock. HTTPS certificate validation
requires a correct clock. See [package mirrors](PKG.md).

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
