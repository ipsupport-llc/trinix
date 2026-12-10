# TNN(1)

## NAME

tnn - run a ternary neural network on a test set

## SYNOPSIS

    tnn MODEL TESTSET [-show N]

## DESCRIPTION

**tnn** loads MODEL, a network with ternary weights in libtnn's format
(tnn(3)), runs it on every image of TESTSET and prints the accuracy,
how many images gave exactly the logits the reference on the host
gave, and the time taken, in three lines:

    NAME: IMAGES images, accuracy PERCENT% (RIGHT right)
    logits equal to the host's: SAME/IMAGES
    MS ms, MS ms per image

The arithmetic is exact integer arithmetic (the weights are trits and
the machine's TDOT instruction multiplies and adds 27 pairs at once),
so the logits must equal the host's to the last digit.

With **-show** N it runs only image N (counted from 0), draws it as a
28 by 28 picture in characters, and prints its label, the answer of
the network, the host's answer and the logits.

A TESTSET file starts with the line `TNNTEST n pixels`; then each
image is two lines: `label host-answer logits...`, and its pixels as
one character each, `0` plus the level. The number of pixels must be
the number of the network's inputs.

## OPTIONS

- **-show** *N*: show test image N and what the network makes of it.
  It must come after TESTSET.

## EXIT STATUS

0 when every image gave the host's logits and answer; 1 when one did
not, or a file could not be read; 2 for a wrong command line.

## FILES

- `/var/db/nn/digits.tnn`: a network that reads handwritten digits.
- `/var/db/nn/digits-test.txt`: its test set.

## EXAMPLES

    tnn /var/db/nn/digits.tnn /var/db/nn/digits-test.txt
    tnn /var/db/nn/digits.tnn /var/db/nn/digits-test.txt -show 3

## STANDARDS

Not in POSIX; trinix's own. The model files hold trits packed 27 to a
word and are installed on both machines' disks (in a riscv64 file a
word is 8 bytes of BCT, and libtnn computes through <tern.h> there,
with the same logits).
/usr/share/doc/handbook/08-neural-networks.md tells more.

## SEE ALSO

trilm(1), tnn(3), tern(3), ternary(7)
