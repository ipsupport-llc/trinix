# RANDOM(4)

## NAME

random, urandom - random numbers from the kernel

## SYNOPSIS

    /dev/random         (major 4)
    /dev/urandom        (major 4)

## DESCRIPTION

Both names are the same device: a ChaCha20 generator (RFC 8439) whose
output is a byte, 0 to 255, in every tryte (on riscv64, every byte)
read. A read never waits.

Every read first mixes 256 fresh bits from the machine's ENTROPY
register into the key: the emulator fills that register from the host's
cryptographic random source. Then it makes ChaCha20 blocks: the first
half of the first block becomes the next key, so what was handed out
cannot be computed again from the state ("fast key erasure"), and the
following blocks are the output.

An emulator without the register reads it as 0; the key is then mixed
from the clock and the instruction counter, which is not secret, and
the boot log says so.

Writes are accepted and thrown away; they add nothing to the key.

The kernel's own random numbers, such as TCP's initial sequence
numbers, come from the same generator.

## EXAMPLES

    od -An -tu1 -N16 /dev/urandom

## STANDARDS

Not in POSIX; as on Linux, both names read at once. crypt(3) takes
its salts and dropbear(8) its keys from here.

## SEE ALSO

null(4), zero(4), crypt(3), dropbear(8)
