# QEMU-GA(8)

## NAME

qemu-ga - answer QEMU guest agent requests

## SYNOPSIS

    /sbin/qemu-ga

## DESCRIPTION

The agent runs in the foreground as root. It reads JSON requests
from the host, one per line, on the virtio serial guest agent port.
Enable the port in the VM configuration before starting the guest.
The service is off by default.

The agent handles synchronization, ping, command discovery, OS and
host information, time, IPv4 interfaces, root TFS usage and shutdown.
The host can request powerdown, halt or reboot through shutdown(8).
A successful shutdown has no reply.

Filesystem freeze and thaw both call sync(2) and return zero.
Status stays thawed. Applications may keep writing during a snapshot.

## FILES

    /dev/vport/org.qemu.guest_agent.0
    /etc/os-release
    /usr/lib/os-release
    /etc/rc.conf

## EXAMPLES

    sysrc qemu_ga_enable=YES
    service qemu_ga start

## STANDARDS

The agent implements a subset of the QEMU guest agent protocol,
including guest-sync-delimited with the 0xff delimiter. It accepts
literal command names and integer numbers on lines under 8192 bytes.
Unknown commands return CommandNotFound. POSIX does not specify it.

## SEE ALSO

vport(4), service(8), shutdown(8)
