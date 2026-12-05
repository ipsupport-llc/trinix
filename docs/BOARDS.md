# Trinix on RISC-V boards

The standard SBI boot enters the kernel in S mode with paging off,
the hardware hart ID in `a0` and a flattened device tree in `a1`.
The loader supplies a writable binary TFS image as the initrd. Trinix
mounts it as its root disk. File changes last until the next boot.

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
5. Expect U-Boot's `Starting kernel ...`, then the Trinix banner, the
   SBI and four-hart lines, the root mount, and a `root@trinix` prompt.
   Try `uname -m`, `ls /`, and `echo hello >/tmp/hello; cat /tmp/hello`.
   `/proc/cpuinfo` reports the timer and console route. Trinix asks
   OpenSBI for shutdown or reboot through SBI SRST. The board firmware
   determines whether that operation is implemented.

Additional QEMU checks booted a virt link using RAM at `0xc0000000`,
mounted an initrd above 4 GiB, and reached a shell over a shift-2,
32-bit-access 16550 on the Xiangshan Kunminghu machine in polled mode.
The VisionFive 2 build has yet to boot on the board. Its UART wiring
and pinmux, PLIC delivery, OpenSBI and U-Boot handoff, and four-hart
execution still need hardware verification. Trinix uses the SD card
through U-Boot at load time only. A Trinix SD driver is the next step.

## Kernel details

The kernel selects the FDT memory bank containing the Image and
keeps the existing frame allocator ceiling. It reserves the initrd,
the FDT itself, its reservation list and static `/reserved-memory`
ranges before allocating frames. The RAM disk transfers ordinary
memory, so its flush completes without a hardware write. The firmware
path supplies neither wall-clock time nor entropy.

The boot hart takes logical CPU 0. SBI HSM and IPI use the FDT hardware
IDs for the other logical CPUs. The timer chooses Sstc per hart
from `riscv,isa-extensions` or `riscv,isa`. When Sstc is absent it uses
SBI TIME with `timebase-frequency`. SBI RFENCE invalidates translations
on remote harts before reclaimed frames can be used again.
`fence.i` on the Image entry, address-space load and module load
synchronizes the instruction stream with code written to memory.
On boards the UART and PLIC have supervisor-only virtual mappings.
UART input polls at timer ticks if the tree has no usable PLIC route.
