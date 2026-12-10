#!/bin/sh
# tests/x86/cc/run.sh - suite x86cc: the compiler tests of tests/cc built
# for x86_64 (trc, tas and tld with --target=x86_64, tests/x86/cc/crt.tas,
# a static Linux ELF) and run on an x86-64 machine, compared with the
# host cc's output (docs/PORT-X86-64.md §2).
#
# The reference is built with -fsigned-char, as char is signed on
# x86-64; NAME.want.x86_64 next to a test replaces it where a result
# the machine defines (a float conversion out of range) differs from
# the host's. A test marked `/* targets: trivm */` is about the ternary
# machine and is left out.
#
# X86RUN overrides the command that runs a program (one ELF path
# argument is appended). Without it: qemu-x86_64 when installed, else
# one linux/amd64 Docker container for the whole suite (Colima on
# this host), else the programs are only built.
cd "$(dirname "$0")/../../.."
O=out/test-x86cc
mkdir -p $O
RUN=$X86RUN
CTR=
cleanup() { if [ -n "$CTR" ]; then docker rm -f "$CTR" > /dev/null 2>&1; fi; }
trap cleanup EXIT INT TERM
if [ -z "$RUN" ] && command -v qemu-x86_64 > /dev/null 2>&1; then
    RUN=qemu-x86_64
elif [ -z "$RUN" ] && command -v docker > /dev/null 2>&1; then
    CTR=x86cc-$$
    if docker run -d --name "$CTR" --platform linux/amd64 -v "$PWD/$O:/x" alpine:latest sleep 3600 > /dev/null 2>&1; then
        RUN=docker
    else
        CTR=
    fi
fi
runone() {
    if [ "$RUN" = docker ]; then
        timeout 120 docker exec "$CTR" "/x/$(basename "$1")"
    else
        timeout 120 $RUN "$1"
    fi
}
out/tas --target=x86_64 -o $O/crt.o tests/x86/cc/crt.tas || exit 1
fail=0 built=0 ran=0
for src in tests/cc/*.c; do
    n=$(basename "$src" .c)
    grep -q '/\* targets: trivm \*/' "$src" && continue
    if ! out/trc --target=x86_64 -I os/include -o $O/$n.tas "$src" 2> $O/$n.err; then echo "FAIL $n (trc)"; cat $O/$n.err; fail=1; continue; fi
    if ! out/tas --target=x86_64 -o $O/$n.o $O/$n.tas 2> $O/$n.err; then echo "FAIL $n (tas)"; cat $O/$n.err; fail=1; continue; fi
    if ! out/tld --target=x86_64 -o $O/$n.elf $O/crt.o $O/$n.o 2> $O/$n.err; then echo "FAIL $n (tld)"; cat $O/$n.err; fail=1; continue; fi
    chmod +x $O/$n.elf
    built=$((built + 1))
    [ -n "$RUN" ] || { echo "built $n"; continue; }
    if [ -f tests/cc/$n.want.x86_64 ]; then cp tests/cc/$n.want.x86_64 $O/$n.want
    else
        ${CC:-cc} -w -fsigned-char -ffp-contract=off -o $O/$n.host "$src" && $O/$n.host > $O/$n.want ||
            { echo "FAIL $n (host)"; fail=1; continue; }
    fi
    runone $O/$n.elf > $O/$n.got 2>&1
    rc=$?
    # Docker runs x86-64 on an arm64 Mac through emulation, and under a
    # full run's load it now and then kills a program with a signal (abi:
    # 1 in 400 there, 0 in 2000 on a real x86-64 CPU; sqlitec the same):
    # such a death gets one more run, and says so. A wrong result does not.
    if [ "$RUN" = docker ] && [ $rc -ge 128 ] && [ $rc -lt 160 ]; then
        echo "note $n: killed by signal $((rc - 128)) under emulation, run again"
        runone $O/$n.elf > $O/$n.got 2>&1
        rc=$?
    fi
    if [ $rc -ne 0 ] || ! cmp -s $O/$n.got $O/$n.want; then
        echo "FAIL $n (rc=$rc)"; diff $O/$n.got $O/$n.want | head -20; fail=1
    else
        echo "ok   $n"; ran=$((ran + 1))
    fi
done
# what x86_64 refuses: the ternary builtins
printf 'long f(long a, long b) { return __tdot(a, b); }\n' > $O/rej_tern.c
if out/trc --target=x86_64 -o $O/rej_tern.tas $O/rej_tern.c > $O/rej_tern.err 2>&1 || ! grep -q "ternary builtin" $O/rej_tern.err; then
    echo "FAIL rej_tern: not refused as expected"; cat $O/rej_tern.err; fail=1
fi
if [ -n "$RUN" ]; then echo "x86cc: $built built, $ran ran and matched the host"
else echo "x86cc: $built built; not run (no qemu-x86_64 or docker)"; fi
exit $fail
