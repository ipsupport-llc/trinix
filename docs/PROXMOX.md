# Trinix in a virtual machine: Proxmox, QEMU, VirtualBox

Two different things run in a virtual machine:

- `trinix-VERSION-proxmox-x86_64.qcow2` is the ternary trinix, the
  real thing: a small Alpine Linux boots trivm, the balanced-ternary
  machine, and trinix runs on it in trits and trytes, as it was
  designed. Its recipe is on the download page.
- `trinix-VERSION-x86_64.qcow2` (and `.img.gz`, the same disk raw)
  is the binary port: the same system compiled for x86-64, running
  natively in the VM, with no host operating system and no ternary
  machine underneath. This page is about that one.

What the VM must have, whatever runs it: a BIOS (not UEFI), the
disk on **virtio** (virtio-blk or virtio-scsi) and, for a network,
a **virtio-net** card. trinix has no drivers for IDE, SATA (AHCI),
LSI or e1000 yet.

## Proxmox VE

On the Proxmox host, with the VM's number and your storage in place
of 901 and local-lvm:

```sh
wget https://trinixos.com/get/VERSION/trinix-VERSION-x86_64.qcow2
qm create 901 --name trinix-x86 --memory 2048 --cores 4 \
    --net0 virtio,bridge=vmbr0 --scsihw virtio-scsi-single
qm importdisk 901 trinix-VERSION-x86_64.qcow2 local-lvm
qm set 901 --scsi0 local-lvm:vm-901-disk-0 --boot order=scsi0
qm start 901
```

(`qm importdisk` prints the disk's name; a disk imported into
another storage names itself accordingly.) The image is a 2 GiB
disk (the file is smaller: it is sparse). For more, before or after
the first start, with the VM stopped:

```
qm resize 901 scsi0 +8G
```

At the next start trinix stretches its partition over the whole disk
and the root file system grows into it (the boot says "disk: partition
1 grew" and "root fs: grew"). An image from before 0.1.0-rc.47 sizes
its partition to the image itself and does not stretch it: sysupdate
then finds no room for the new system ("needs ... free blocks"), and
the partition needs its length set once by hand, as a partitioning
tool would - after that the root grows as above. In the web interface
the same is a VM with the defaults and no disk of its own (on the
OS page "Do not use any media", on the Disks page delete the disk
it offers), then the import above from the shell. `--scsihw` is
needed on the command line only: there `qm create` picks the LSI
controller, which trinix does not drive, while the web interface
picks VirtIO SCSI single.

Proxmox's defaults do the rest:

| setting | Proxmox's default | trinix |
|---|---|---|
| BIOS | SeaBIOS | boots our MBR and second stage (docs/PORT-X86-64.md) |
| machine | i440fx or q35 | both |
| SCSI controller | VirtIO SCSI single | the root disk (target 0, LUN 0) |
| network | VirtIO (paravirtualized) | eth0, its address by DHCP from the bridge's network (/etc/rc.net); a static one in /etc/rc.conf |
| display | Default (std VGA) | the text console, 80x25 |
| serial port | none | not needed: the kernel finds there is none and leaves COM1 alone |
| memory, cores | as offered | SMP up to 8 CPUs |

A disk on **VirtIO Block** instead of the SCSI controller works
too (`--virtio0` in place of `--scsi0`, iothread or not), as does
a VM whose migration or hardware edits leave the devices
transitional: the drivers take the modern (virtio 1.x) interface
when the device offers it and the legacy one otherwise.

Checked on Proxmox VE 9 with KVM, 4 cores and 2 GB: both disk
kinds, with and without a serial port, boot to a login, take an
address by DHCP, build the system from /usr/src and run iperf3
(about 580 Mbit/s to a VM on the same bridge, 3 Gbit/s over
loopback). Releases before 0.1.0-rc.44 stopped at "4 harts" on a
VM without a serial port.

## QEMU

On Linux, with KVM:

```sh
qemu-system-x86_64 -accel kvm -m 2048 -smp 4 \
    -drive file=trinix-VERSION-x86_64.qcow2,if=virtio \
    -nic user,model=virtio-net-pci
```

The window shows the VGA console. `-nic user` is QEMU's own
gateway: trinix gets 10.0.2.15 by DHCP and reaches the host's
network; add `,hostfwd=tcp::2222-:22` to it for ssh in from the
host. `-nic` alone would give an e1000 card, which trinix does not
drive. Without KVM (macOS, or an arm64 host) leave out `-accel kvm`:
QEMU's TCG then runs it, slower. `-serial stdio` puts a second
console in the terminal.

Checked with QEMU 11 under TCG (an arm64 Mac): boots to a login,
10.0.2.15 by DHCP, pings the gateway.

## VirtualBox

Not checked yet. What it would take, from what trinix drives:
convert the disk (`VBoxManage convertfromraw` on the unpacked
`.img`, or `qemu-img convert -O vdi` on the `.qcow2`), a VM of type
"Other/Unknown (64-bit)" with the disk on a **VirtIO SCSI**
controller (the default SATA one is AHCI, which trinix does not
drive), EFI off, and the network adapter set to **Paravirtualized
Network (virtio-net)**.

## Packages and updates

From 0.1.0-rc.45 the mirror has packages for x86_64 too: `pkg update`,
`pkg install NAME` as on the other machines, and the disk comes with
the default ones (kilo, screen, awk, diff, patch). `sysupdate` updates
the system in place, as on the other machines: the new base goes into
the idle tree and its kernel into the other slot, on trial; `reboot`
starts it, and if it never starts well the boot loader goes back to
the old pair. /etc, /root and /home and the installed packages stay.
0.1.0-rc.44 and older have no x86_64 packages or base sets (`pkg
update` answers 404): move to rc.45 or later with a new disk image
once, and sysupdate from there on.

## The console

Open the VM's **Console** (noVNC). The boot loader's slot
messages, the kernel's log and a login are on the VGA screen;
the keyboard is the PS/2 one noVNC types into. Alt-F1..F4
switches between the four screen terminals, as on the board
machines. If you add a serial port to the VM (Hardware → Add →
Serial Port), the same log and another login are on it too
(`/etc/ttys` has both; Proxmox's xterm.js console then reaches
it). Log in as a user you made, or `root` before that.

## Stopping

There is no ACPI handling yet: Proxmox's **Shutdown** (the
power button) has nobody listening, and `poweroff` inside
trinix syncs and halts the CPUs but leaves the VM shown as
running. Run `poweroff`, wait for the console to stop, then
**Stop** the VM in Proxmox - in that order it is a clean
shutdown. Stopping it without the `poweroff` first is a power
loss, and the boot-time fsck then does what it always does.
