# BPF(4)

## NAME

bpf - Berkeley Packet Filter device

## SYNOPSIS

    #include <net/bpf.h>

    /dev/bpf         (major 9)

## DESCRIPTION

`/dev/bpf` captures and injects link-layer frames. It is a cloning
device: every open is an independent capture descriptor with its own
interface binding, filter, buffers, statistics and timeout. Only root
on the host may open it.

A descriptor is bound to an interface with `BIOCSETIF`; `BIOCGETIF`
returns the name. Both use `struct ifreq`. Ethernet interfaces and the
loopback device report `DLT_EN10MB` from `BIOCGDLT`: `lo` carries the
same Ethernet-shaped frames as the rest of trinix's network core, not
the four-byte address-family header of BSD's `DLT_NULL`.
`BIOCGDLTLIST` returns that one data-link type. `BIOCSDLT` accepts
`DLT_EN10MB` and otherwise fails with `EINVAL`.

`read` returns a buffer of records. Each record is:

    struct bpf_hdr {
        struct timeval bh_tstamp;  /* realtime, microseconds */
        bpf_u_int32 bh_caplen;     /* bytes captured here */
        bpf_u_int32 bh_datalen;    /* bytes on the wire */
        u_short bh_hdrlen;         /* header length before the frame */
    };

The frame follows `bh_hdrlen` bytes after the start of the record. The
next record starts at `BPF_WORDALIGN(bh_hdrlen + bh_caplen)` bytes from
it. `bh_hdrlen` includes the padding that makes the network-layer
header aligned. The read buffer passed to `read` must be exactly the
descriptor's buffer length, or the call fails with `EINVAL`.

The buffer length is set with `BIOCSBLEN` before the interface is
bound and read with `BIOCGBLEN`; it is clamped to `BPF_MINBUFSIZE` and
`BPF_MAXBUFSIZE`. Capture uses a store buffer and a hold buffer. A
full store buffer becomes the hold buffer. If the hold buffer is still
unread when the second buffer fills, packets are dropped and counted.
A full capture never blocks the receive or transmit path.

`BIOCSETF` installs a classic BPF filter and flushes buffered packets
and statistics; `BIOCSETFNR` installs one without the flush. `struct
bpf_program` names an array of `struct bpf_insn`, at most
`BPF_MAXINSNS` instructions. The kernel validates the program: forward
jumps only, in range, valid opcodes, scratch memory below
`BPF_MEMWORDS`, no division or modulo by a zero constant, and a final
`RET`. Packet loads are big-endian. An out-of-range packet load, or a
division or modulo by zero in the X form, rejects the packet. The
instruction set is the classic one: `LD`, `LDX`, `ST`, `STX`, `ALU`,
`JMP`, `RET` and the `TAX`/`TXA` misc instructions, with absolute,
indirect, length and `MSH` packet access.

`BIOCGSTATS` fills `struct bpf_stat`: `bs_recv` is the number of
packets given to the filter, including ones later dropped, and
`bs_drop` is the number accepted but dropped for lack of buffer space.
`BIOCFLUSH` discards buffered packets and resets both counters.

A read normally waits for a full buffer. `BIOCSRTIMEOUT` sets a
`struct timeval` read timeout and `BIOCGRTIMEOUT` reads it back. When
the timeout expires, a read returns the partial buffer, or zero if no
packet has arrived. `BIOCIMMEDIATE` makes packets readable as soon as
they arrive. A descriptor can also be made non-blocking with `FIONBIO`
or `O_NONBLOCK`; an empty read then fails with `EAGAIN`, while a read
with packets in the store buffer rotates and returns them. `poll`
reports `POLLIN` when a read would have packets and `POLLOUT` when the
descriptor is bound.

`FIONREAD` reports the bytes immediately available. `BIOCPROMISC` puts
the bound interface in promiscuous mode. Promiscuous use is counted
per interface; the emulator NICs already receive all frames, while the
VisionFive 2 GMAC sets its receive-all bit. `BIOCSDIRECTION` takes
`BPF_D_IN`, `BPF_D_OUT` or `BPF_D_INOUT` and selects received frames,
transmitted frames or both. `BIOCGDIRECTION` returns the value. The
older names `BIOCSSEESENT` and `BIOCGSEESENT` are aliases. Timestamps
come from `CLOCK_REALTIME` with microsecond units.

`write` sends one complete frame on the bound interface. When
`BIOCSHDRCMPLT` is zero (the default), the kernel fills the Ethernet
source address from the interface. When it is one, the frame is sent
unchanged. `BIOCGHDRCMPLT` reads the flag.

`BIOCVERSION` returns `struct bpf_version`, currently major 1, minor
1. The ioctl numbers use the BSD `_IO`, `_IOR`, `_IOW` and `_IOWR`
encoding and the numbers FreeBSD gives the `BIOC*` calls. There is no
zero-copy buffering and no `BIOCSTSTAMP`: records always use
`struct bpf_hdr` and microsecond `struct timeval` timestamps.

## FILES

- `/dev/bpf`
- `<net/bpf.h>`

## EXAMPLES

Open a capture on `eth0` and install a filter:

    int fd = open("/dev/bpf", O_RDWR);
    struct ifreq ifr = {0};
    strcpy(ifr.ifr_name, "eth0");
    ioctl(fd, BIOCSETIF, &ifr);

    struct bpf_insn all[] = { BPF_STMT(BPF_RET|BPF_K, 1500) };
    struct bpf_program p = { 1, all };
    ioctl(fd, BIOCSETF, &p);

## STANDARDS

The interface follows FreeBSD bpf(4), with trinix's native word size
in the structures and ioctl encoding. Loopback reports `DLT_EN10MB`
for the reason above. Timeout handling in `poll` does not implement
every BSD corner; `poll` is a readiness report, while `read` applies
the timeout.

## SEE ALSO

read(2), write(2), ioctl(2), poll(2), ifconfig(8), ping(1)
