#!/bin/sh
# tests/rv64/cc/run.sh - suite rv64cc: the compiler tests of tests/cc built for
# riscv64 (trc, tas and tld with --target=riscv64, tests/rv64/cc/crt.tas)
# and, where trivm's RV64 core exists, run with `trivm -m rv64` and
# compared with the host cc's output (docs/TOOLCHAIN-TARGETS-PLAN.md §5.4).
#
# The reference is built with -funsigned-char, as char is unsigned on
# riscv64; NAME.want.riscv64 next to a test replaces it where a size or
# a wrap differs from the host's (tests/rv64/cc/NAME.want for a test of
# that directory whose answer is riscv64's own). A test marked `/* targets: trivm */`
# is about the ternary machine and is left out.
#
# A test marked `links: libc` links trinix's libc for riscv64
# (out/riscv64/lib/libc.a, from make buildworld TARGET=riscv64) and runs
# under tests/rv64/cc/libcrt.tas, which answers its system calls; the
# host builds it against its own libc (and libm). libm.c's results are
# compared within 1 ulp (ulpcmp.py) instead of byte for byte.
#
# fpio, fpops and libm have their answers in tests/rv64/cc/NAME.want
# (made on an arm64 Mac): the host's own answer is not one where the C
# standard leaves room (glibc writes %a of a subnormal unnormalised; an
# out-of-range double to long is undefined, and x86-64 does not saturate
# as RISC-V does), and our libc's are the ones checked.
#
# RV64RUN overrides the command that runs a program (default: out/trivm
# -m rv64 when the core is built in, else the programs are only built).
cd "$(dirname "$0")/../../.."
O=out/test-rv64cc
mkdir -p $O
RUN=$RV64RUN
if [ -z "$RUN" ] && [ -d emulator/src/rv64 ]; then RUN="out/trivm -m rv64"; fi
out/tas --target=riscv64 -o $O/crt.o tests/rv64/cc/crt.tas || exit 1
out/tas --target=riscv64 -o $O/libcrt.o tests/rv64/cc/libcrt.tas || exit 1
LIBC=out/riscv64/lib/libc.a
fail=0 built=0 ran=0
for src in tests/cc/*.c tests/rv64/cc/*.c; do
    n=$(basename "$src" .c)
    grep -q '/\* targets: trivm \*/' "$src" && continue
    if ! out/trc --target=riscv64 -I os/include -o $O/$n.tas "$src" 2> $O/$n.err; then echo "FAIL $n (trc)"; cat $O/$n.err; fail=1; continue; fi
    if ! out/tas --target=riscv64 -o $O/$n.o $O/$n.tas 2> $O/$n.err; then echo "FAIL $n (tas)"; cat $O/$n.err; fail=1; continue; fi
    if grep -q 'links: libc' "$src"; then
        [ -f $LIBC ] || { echo "FAIL $n: no $LIBC (make buildworld TARGET=riscv64)"; fail=1; continue; }
        objs="$O/libcrt.o $O/$n.o $LIBC" hostlibs=-lm
    else objs="$O/crt.o $O/$n.o" hostlibs=; fi
    if ! out/tld --target=riscv64 -o $O/$n.elf $objs 2> $O/$n.err; then echo "FAIL $n (tld)"; cat $O/$n.err; fail=1; continue; fi
    built=$((built + 1))
    [ -n "$RUN" ] || { echo "built $n"; continue; }
    if [ -f tests/cc/$n.want.riscv64 ]; then cp tests/cc/$n.want.riscv64 $O/$n.want
    elif [ -f tests/rv64/cc/$n.want ]; then cp tests/rv64/cc/$n.want $O/$n.want
    else
        ${CC:-cc} -w -funsigned-char -ffp-contract=off -o $O/$n.host "$src" $hostlibs && $O/$n.host > $O/$n.want ||
            { echo "FAIL $n (host)"; fail=1; continue; }
    fi
    timeout -k 10 120 $RUN $O/$n.elf > $O/$n.got 2>&1
    rc=$?
    if [ $n = libm ]; then
        if [ $rc -eq 0 ] && python3 -I tests/rv64/cc/ulpcmp.py $O/$n.got $O/$n.want > $O/$n.ulp; then
            echo "ok   $n ($(tail -1 $O/$n.ulp))"; ran=$((ran + 1))
        else echo "FAIL $n (rc=$rc)"; tail -30 $O/$n.ulp; fail=1; fi
        continue
    fi
    if [ $rc -ne 0 ] || ! cmp -s $O/$n.got $O/$n.want; then
        echo "FAIL $n (rc=$rc)"; diff $O/$n.got $O/$n.want | head -20; fail=1
    else
        echo "ok   $n"; ran=$((ran + 1))
    fi
done
# tld across objects (tests/rv64/cc/link): a TLIB8 member, CALL, TAIL,
# BRANCH and JAL into another object, HI20/LO12_S to its data, ABS32,
# -s; and -r, whose flat image must run from the base to the end its
# map names
L=tests/rv64/cc/link
if out/tas --target=riscv64 -o $O/link1.o $L/link1.tas && out/tas --target=riscv64 -o $O/link2.o $L/link2.tas &&
   out/tld --target=riscv64 -A $O/link.a $O/link2.o &&
   out/tld --target=riscv64 -s -o $O/link.elf $O/crt.o $O/link1.o $O/link.a &&
   out/tld --target=riscv64 -r -b 2147483648 -M $O/link.map -o $O/link.bin $O/crt.o $O/link1.o $O/link.a &&
   [ "$(wc -c < $O/link.bin | tr -d ' ')" = "$(awk 'NR == 1 { split($4, t, "\\."); sub("\\.\\.", "", $8); print $8 - t[1]; exit }' $O/link.map)" ]; then
    built=$((built + 1))
    if [ -n "$RUN" ]; then
        timeout -k 10 20 $RUN $O/link.elf > $O/link.got 2>&1
        if [ $? -eq 0 ] && [ "$(cat $O/link.got)" = OK ]; then echo "ok   link"; ran=$((ran + 1))
        else echo "FAIL link: $(cat $O/link.got)"; fail=1; fi
    fi
else echo "FAIL link (tas, tld or -r)"; fail=1; fi
# what riscv64 refuses: the ternary builtins
printf 'long f(long a, long b) { return __tdot(a, b); }\n' > $O/rej_tern.c
for r in "rej_tern:ternary builtin"; do
    n=${r%%:*}
    if out/trc --target=riscv64 -o $O/$n.tas $O/$n.c > $O/$n.err 2>&1 || ! grep -q "${r#*:}" $O/$n.err; then
        echo "FAIL $n: not refused as expected"; cat $O/$n.err; fail=1
    fi
done
if [ -n "$RUN" ]; then echo "rv64cc: $built built, $ran ran and matched the host"
else echo "rv64cc: $built built; not run (no RV64 core in trivm yet)"; fi
exit $fail
