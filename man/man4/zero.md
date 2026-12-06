# ZERO(4)

## NAME

zero - an endless supply of zeros

## SYNOPSIS

    /dev/zero           (major 3)

## DESCRIPTION

A read from /dev/zero fills the whole buffer with zeros (zero trytes on
trivm, zero bytes on riscv64); writes are accepted and thrown away.

## EXAMPLES

    dd if=/dev/zero of=blank bs=2187 count=10

## STANDARDS

Not in POSIX; as on other Unix systems.

## SEE ALSO

null(4), random(4), dd(1)
