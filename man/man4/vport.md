# VPORT(4)

## NAME

vport - named virtio serial ports

## SYNOPSIS

    /dev/vport/NAME       (major 20)

## DESCRIPTION

On x86-64 the kernel negotiates multiple ports with the first virtio
serial controller. Each named port appears under its host-supplied
name with mode 0600. Only root outside a jail may open a port. A
second open fails with EBUSY. The host receives open and close events.

Reads wait for bytes and writes wait for the host to connect and for
transmit space. A disconnect leaves the port open for reconnection.
Nonblocking calls return EAGAIN when they would wait. Both poll(2)
and kqueue(2) report readiness. Removal wakes waiters with a hangup.

## SEE ALSO

devfs(4), qemu-ga(8)
