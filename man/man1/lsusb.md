# LSUSB(1)

## NAME

lsusb - list USB devices

## SYNOPSIS

    lsusb

## DESCRIPTION

**lsusb** prints one line for each device the riscv64 USB enumerator
found while booting (none with `usb=0`):

    Bus 001 Device 002: ID 0627:0001 QEMU USB Keyboard

The device number is the enumeration order, 1 for the first device
trinix addressed. The product string is printed when the device had a
readable one. There is no output when USB support is off or no device
was found.

The lines come from `/proc/bus/usb`, which also has the port path,
speed, class and the driver trinix bound (`hub`, `usbkbd`, `usbmouse`,
both as `usbkbd,usbmouse` for a receiver, `usbmsc` or `none`).

## EXIT STATUS

0 on success, 1 when `/proc/bus/usb` cannot be read.

## FILES

- `/proc/bus/usb`: the USB device table.

## EXAMPLES

    lsusb
    cat /proc/bus/usb

## STANDARDS

Not in POSIX. The output follows the short form of Linux lsusb(8),
without the vendor and product names of Linux's USB ID database and
without its options. Only the devices trinix enumerated itself are
listed.

## SEE ALSO

lspci(1)
