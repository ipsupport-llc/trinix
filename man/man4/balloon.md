# BALLOON(4)

## NAME

balloon - virtio memory balloon and free page reporting

## SYNOPSIS

    virtio-balloon-pci

## DESCRIPTION

The x86-64 kernel starts a balloon thread when it finds a virtio
balloon controller. There is no device file. The host sets the target
in pages of 4096 bytes. Inflation takes frames from the allocator.
Deflation returns them after the host acknowledges their page numbers.

Inflation leaves at least 8 MiB free. If the host offers deflation
on memory pressure, the allocator can reclaim balloon pages when
free memory runs low. The thread then waits five seconds before
resuming inflation.

The statistics queue supplies total, free, available and buffer cache
bytes. The cache has a fixed size, so available memory equals free
memory. Both swap counters are zero.

With free page reporting enabled, the thread periodically lends
aligned runs of at least 2 MiB of freed frames to the host for
discard. A run is unavailable until the device returns it. Reporting
does not change the balloon target. The kernel skips reports while
checking free memory for stray writes with vmcheck.

## SEE ALSO

vport(4)
