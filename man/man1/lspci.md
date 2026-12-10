# LSPCI(1)

## NAME

lspci - list PCI devices

## SYNOPSIS

    lspci

## DESCRIPTION

**lspci** prints one line for each PCI or PCIe function the riscv64
PCI enumerator found while booting (none with `usb=0`):

    00:01.0 0c0330: 1b36:000d

The fields are the bus, device and function numbers, the class,
subclass and programming interface as six hexadecimal digits, and the
vendor and device IDs. There is no output when the PCI bus was not
enumerated.

`/proc/bus/pci` has the same information together with the memory
BARs trinix assigned, as `barN=address/size` fields.

## EXIT STATUS

0 on success, 1 when `/proc/bus/pci` cannot be read.

## FILES

- `/proc/bus/pci`: the PCI function table.

## EXAMPLES

    lspci
    cat /proc/bus/pci

## STANDARDS

Not in POSIX. The output is close to the short form of Linux
lspci(8), but trinix has no PCI ID name database and this command has
no options. Only functions enumerated by the boot-time PCI scan are
listed.

## SEE ALSO

lsusb(1)
