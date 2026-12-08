# Trinix in a Proxmox VM

The x86-64 trinix runs natively in a KVM virtual machine: no host
operating system and no emulator inside the VM. (The
`trinix-VERSION-proxmox-x86_64.qcow2` image is a different thing:
Alpine that boots the trivm emulator with the ternary trinix.
This page is about `trinix-VERSION-x86_64.qcow2`, the native one.)

## Import the disk

Create a VM with Proxmox's defaults, without a disk of its own
(name, memory and core count as you like; on the OS page pick
"Do not use any media", on the Disks page delete the disk it
offers). Then import the release disk and attach it:

```sh
qm importdisk <vmid> trinix-VERSION-x86_64.qcow2 <storage>
qm set <vmid> --scsi0 <storage>:vm-<vmid>-disk-0
qm set <vmid> --boot order=scsi0
```

(`qm importdisk` prints the disk's name; an imported disk
imported into another storage names itself accordingly.)

No VM settings beyond the defaults are required:

| setting | Proxmox's default | trinix |
|---|---|---|
| BIOS | SeaBIOS | boots our MBR and second stage (docs/PORT-X86-64.md) |
| machine | i440fx or q35 | both |
| SCSI controller | VirtIO SCSI single | the root disk (target 0, LUN 0) |
| network | VirtIO (paravirtualized) | eth0, 10.0.2.15 by /etc/rc.net as everywhere; edit rc.net for the VM's network |
| display | Default (std VGA) | the text console, 80x25 |
| serial port | none | not needed |
| memory, cores | as offered | SMP up to 8 CPUs |

A disk on **VirtIO Block** instead of the SCSI controller works
too (`--virtio0` in place of `--scsi0`), as does a VM whose
migration or hardware edits leave the devices transitional:
the drivers take the modern (virtio 1.x) interface when the
device offers it and the legacy one otherwise.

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
