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

Every read mixes fresh hardware entropy into the key when available.
The emulator supplies the host's cryptographic random data through
its ENTROPY register. VisionFive 2 uses the JH7110 hardware generator.
On an SBI/FDT boot, the kernel can also take a one-time seed from
`/chosen/rng-seed`, or from the 64-bit `kaslr-seed` if that is all
the firmware supplies. Seed bytes are cleared from the in-memory tree
after use. The boot log identifies the source.

The generator makes ChaCha20 blocks. The first half of the first
block becomes the next key, so the current state cannot reconstruct
past output. The following blocks are the output. When no seed is
available, the fallback uses public timing data and the boot log
reports that the generator is insecure.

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
