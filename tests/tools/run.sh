#!/bin/sh
# tests/tools/run.sh - suite tools: tas and tld refuse bad input with a
# message (never a hang, a crash or a silently wrong object), and take
# what they should. Both targets. Host-side, seconds.
cd "$(dirname "$0")/../.."
O=out/test-tools
rm -rf $O; mkdir -p $O
fail=0
n=0
# bad NAME TARGET MESSAGE ASSEMBLY: tas must exit 1 with MESSAGE
bad() {
    printf "$4" > $O/$1.tas
    timeout 10 out/tas --target=$2 -o $O/$1.o $O/$1.tas > $O/$1.err 2>&1
    rc=$?
    n=$((n + 1))
    if [ $rc -ne 1 ] || ! grep -q -- "$3" $O/$1.err; then
        echo "FAIL tools: $1 ($2): exit $rc, wanted 1 and '$3':"; cat $O/$1.err; fail=1
    fi
}
# good NAME TARGET ASSEMBLY: tas must take it
good() {
    printf "$3" > $O/$1.tas
    n=$((n + 1))
    timeout 10 out/tas --target=$2 -o $O/$1.o $O/$1.tas > $O/$1.err 2>&1 ||
        { echo "FAIL tools: $1 ($2) refused:"; cat $O/$1.err; fail=1; }
}
for t in trivm riscv64; do
    bad unterm-$t $t "unterminated string" '        .data\n        .asciz "oops\n'
    bad strjunk-$t $t "junk after the string" '        .data\n        .asciz "ok" x\n'
    bad bss-$t $t "data in .bss" '        .bss\n        .zero 2\n        .word 5\n'
    bad longname-$t $t "longer than 127" "        .data\n        .word $(printf 'n%.0s' $(seq 1 130))\n"
    good bsszero-$t $t '        .bss\n        .zero 9\n        .word 0\n'
done
bad align-riscv64 riscv64 "power of two" '        .text\n        .align 4611686018427387905\n'
bad reg-trivm trivm "bad register" '        .text\n        ADD r1, r2x, r3\n'
bad memjunk-trivm trivm "junk after )" '        .text\n        LDW r1, 4(r2)x\n'
bad charlit-trivm trivm "bad number" "        .data\n        .word 'ab'\n"
bad tryte-trivm trivm "out of range" '        .data\n        .tryte 20000\n'
bad indata-trivm trivm "outside .text" '        .data\n        ADD r1, r2, r3\n'
cat > $O/chars-trivm.tas <<'TAS'
        .data
        .word 'a'
        .word '\n'
        .tryte 19682, -9841
TAS
n=$((n + 1))
out/tas -o $O/chars-trivm.o $O/chars-trivm.tas > $O/chars.err 2>&1 || { echo "FAIL tools: chars refused"; cat $O/chars.err; fail=1; }
# a line longer than the buffer is refused, not cut
python3 -c "print('        .data\n        .asciz \"' + 'x' * 5000 + '\"')" > $O/long.tas
n=$((n + 1))
if out/tas -o $O/long.o $O/long.tas > $O/long.err 2>&1 || ! grep -q "line longer" $O/long.err; then
    echo "FAIL tools: a 5000-character line was taken"; fail=1
fi
# trc: a code point a tryte cannot hold becomes '?' (not a wrapped tryte)
printf 'char s[] = "a\357\267\274\343\201\202";\n' > $O/wide.c
n=$((n + 1))
if ! out/trc $O/wide.c > $O/wide.tas 2> $O/wide.err ||
   ! grep -q '\.tryte 97, 63, 12354$' $O/wide.tas; then
    echo "FAIL tools: trc on U+FDFC in a string:"; cat $O/wide.err; grep tryte $O/wide.tas; fail=1
fi
# tld: a cut object is an error (exit 1), not a crash
for t in trivm riscv64; do
    printf '        .text\n        .global _start\n_start: RET\n' > $O/cut-$t.tas
    out/tas --target=$t -o $O/cut-$t.o $O/cut-$t.tas
    head -c 20 $O/cut-$t.o > $O/cut-$t.bad.o
    timeout 10 out/tld --target=$t -o $O/cut-$t.out $O/cut-$t.bad.o > $O/cut-$t.err 2>&1
    rc=$?
    n=$((n + 1))
    [ $rc -eq 1 ] || { echo "FAIL tools: tld on a cut $t object: exit $rc"; cat $O/cut-$t.err; fail=1; }
done
# tld -b takes 0x..., and --target may follow -A's objects
n=$((n + 2))
out/tld --target=riscv64 -b 0x10000 -o $O/hex.out $O/cut-riscv64.o > $O/hex.err 2>&1 ||
    { echo "FAIL tools: tld -b 0x10000"; cat $O/hex.err; fail=1; }
out/tld -A $O/lib.a $O/cut-riscv64.o --target=riscv64 > $O/ar.err 2>&1 ||
    { echo "FAIL tools: tld -A ... --target=riscv64"; cat $O/ar.err; fail=1; }
# trc -D values are read as a #define's body: a string, a negative
# number, a bare name (=1); -D NAME as two words too
printf 'char *s = S; long n = N, p = P, w = W;\n' > $O/defs.c
for t in trivm riscv64; do
    n=$((n + 1))
    case $t in                                  # -3 and 7 as each target writes them
    trivm) neg='-3' seven=' 7$' ;;
    riscv64) neg='253, 255, 255, 255' seven='byte 7, 0' ;;
    esac
    if out/trc --target=$t -DS=\"tri\" -DN=-3 -DP -D W=7 -o $O/defs-$t.tas $O/defs.c > $O/defs-$t.err 2>&1 &&
       grep -q '116, 114, 105, 0' $O/defs-$t.tas && grep -q -- "$neg" $O/defs-$t.tas &&
       grep -q "$seven" $O/defs-$t.tas; then :
    else echo "FAIL tools: trc -D values ($t)"; cat $O/defs-$t.err; fail=1; fi
done
# kzip: a kernel with the S-mode mark behind the stub, round trip
# checked by kzip itself; no mark, or a stub over the kernel, refused
out/tas --target=riscv64 -o $O/kzstub.o os/boot/riscv64/kzstub.tas > $O/kz.err 2>&1 &&
out/tld --target=riscv64 -b 0x83000000 -e kz_start -o $O/kzstub.elf $O/kzstub.o >> $O/kz.err 2>&1 &&
out/tld --target=riscv64 -b 0x80000000 -e kz_start -o $O/kzlow.elf $O/kzstub.o >> $O/kz.err 2>&1 ||
    { echo "FAIL tools: the kzip stub does not build"; cat $O/kz.err; fail=1; }
printf '        .text\n        .global _start\n_start: J .Lgo\n        .byte 83, 73, 66, 83\n.Lgo:   J .Lgo\n        .data\n        .asciz "trinix version 0.1 (trc, the trinix C compiler) #9 abc1234 x"\n        .zero 9000\n        .asciz "end"\n        .bss\n        .zero 70000\n' > $O/kk.tas
printf '        .text\n        .global _start\n_start: J _start\n        .word 0\n' > $O/kn.tas
for k in kk kn; do
    out/tas --target=riscv64 -o $O/$k.o $O/$k.tas >> $O/kz.err 2>&1 &&
    out/tld --target=riscv64 -b 0x80000000 -e _start -o $O/$k.elf $O/$k.o >> $O/kz.err 2>&1 ||
        { echo "FAIL tools: the kzip test kernel $k"; cat $O/kz.err; fail=1; }
done
n=$((n + 4))
out/kzip -o $O/kk.z $O/kzstub.elf $O/kk.elf > $O/kz.out 2>&1 && grep -q 'bytes of kernel in' $O/kz.out &&
    LC_ALL=C grep -q 'C compiler) #9 abc1234' $O/kk.z ||
    { echo "FAIL tools: kzip on a small kernel (or no version line in its output)"; cat $O/kz.out; fail=1; }
out/kzip -o $O/kn.z $O/kzstub.elf $O/kn.elf > $O/kz.out 2>&1
[ $? -eq 1 ] && grep -q 'KERNEL_SMODE' $O/kz.out || { echo "FAIL tools: kzip took a kernel without KERNEL_SMODE"; cat $O/kz.out; fail=1; }
out/kzip -o $O/kl.z $O/kzlow.elf $O/kk.elf > $O/kz.out 2>&1
[ $? -eq 1 ] && grep -q 'overlaps' $O/kz.out || { echo "FAIL tools: kzip took a stub over the kernel"; cat $O/kz.out; fail=1; }
out/kzip -o $O/kx.z $O/kk.elf $O/kk.elf > $O/kz.out 2>&1
[ $? -eq 1 ] && grep -q 'kz_payload' $O/kz.out || { echo "FAIL tools: kzip took a stub without kz_payload"; cat $O/kz.out; fail=1; }
[ $fail -eq 0 ] && echo "ok   tools (trc, tas, tld and kzip: $n checks of bad and good input, both targets)" && rm -rf $O
exit $fail
