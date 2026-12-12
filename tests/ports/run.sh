#!/bin/sh
# tests/ports/run.sh [trivm|riscv64] [PORT...] - suites ports and
# rv64ports: each port's own check (docs/PORTING.md "The check").
#
# A port with a check has ports/NAME/check.sh, a sh script for trinix,
# and ports/NAME/check.out, what it must print (stdout and stderr
# together), or check.MACHINE.out where one machine prints otherwise.
# Its programs (NAME_PROGS, as built for the machine) go to
# /root/port/NAME/bin on a fresh disk, ahead of the rest of PATH, with
# the files of ports/NAME/check.d/ (if any) in the directory the
# script starts in, /root/port/NAME/w. The script's output must be the
# file's, byte for byte, and its exit status 0. Without PORT, every
# port that has a check.sh.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
[ $# -gt 0 ] && shift
case $M in
trivm) N=ports; emu=""; boot=out/bios.trx; OSO=out/os; X=trx ;;
riscv64) N=rv64ports; emu="-m rv64 --no-host-calls"; boot=out/riscv64/bios.elf; OSO=out/riscv64; X=elf ;;
*) echo "usage: tests/ports/run.sh [trivm|riscv64] [PORT...]"; exit 2 ;;
esac
if [ $# -gt 0 ]; then PORTS="$*"; else
    PORTS=$(for c in ports/*/check.sh; do [ -f "$c" ] && basename $(dirname $c); done)
fi
[ -n "$PORTS" ] || { echo "ok   $N: no port has a check"; exit 0; }
O=out/test-$N
D=$O.img
rm -rf $O $D
mkdir -p $O
fail=0
ok() { echo "ok   $N: $1"; }
bad() { echo "FAIL $N: $1"; fail=1; }

# the programs each port builds, from its Makefile.trinix
progs() { sed -n "s/^$1_PROGS *= *//p" ports/$1/Makefile.trinix; }

MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; tail $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs mkdir $D /root/port
G=$O/guest.sh
echo 'cd /root/port' > $G
for p in $PORTS; do
    [ -f ports/$p/check.sh ] || { bad "$p: no ports/$p/check.sh"; continue; }
    out/tfs mkdir $D /root/port/$p
    out/tfs mkdir $D /root/port/$p/bin
    out/tfs mkdir $D /root/port/$p/w
    missing=
    for b in $(progs $p); do
        if [ -f $OSO/ports/$p/$b.$X ]; then out/tfs put $D $OSO/ports/$p/$b.$X /root/port/$p/bin/$b
        else missing="$missing $b"; fi
    done
    [ -z "$missing" ] || { bad "$p: not built for $M:$missing (make buildworld TARGET=$M)"; continue; }
    # a port's run-time data the build makes (NAME_DATA in its Makefile.trinix: file's magic)
    for d in $(sed -n "s/^${p}_DATA *= *//p" ports/$p/Makefile.trinix 2>/dev/null); do
        [ -f $OSO/ports/$p/$d ] && out/tfs put $D $OSO/ports/$p/$d /root/port/$p/bin/$d
    done
    out/tfs put $D ports/$p/check.sh /root/port/$p/check.sh
    if [ -d ports/$p/check.d ]; then
        for f in $(cd ports/$p/check.d && find . -type f | sort); do
            dest=${f#./}
            case $f in
                *.bytes) out/tfs putb "$D" "ports/$p/check.d/$f" "/root/port/$p/w/${dest%.bytes}" ;;
                *) out/tfs put "$D" "ports/$p/check.d/$f" "/root/port/$p/w/${f#./}" ;;
            esac
        done
    fi
    cat >> $G <<EOG
chmod 755 /root/port/$p/bin/* 2>/dev/null
(cd /root/port/$p/w && PATH=/root/port/$p/bin:\$PATH sh ../check.sh > ../out 2>&1; echo \$? > ../rc)
echo "port $p done"
EOG
done
out/tfs put $D $G /root/port/guest.sh

timeout 1500 python3 -I tests/lib/drive.py -t 1400 -- out/trivm $emu -d $D $boot > $O/console.raw 2>&1 <<'EOS'
sh /root/port/guest.sh > /root/port/guest.log 2>&1; echo "ports status $?"
?^ports status
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' $O/console.raw > $O/console.log
[ $rc -eq 0 ] || bad "the guest exited $rc (console $O/console.log)"

for p in $PORTS; do
    [ -f ports/$p/check.sh ] || continue
    want=ports/$p/check.$M.out
    [ -f $want ] || want=ports/$p/check.out
    out/tfs cat $D /root/port/$p/out > $O/$p.out 2>/dev/null || : > $O/$p.out
    r=$(out/tfs cat $D /root/port/$p/rc 2>/dev/null)
    if [ ! -f $want ]; then bad "$p: no $want (its output is in $O/$p.out)"
    elif [ "$r" != 0 ]; then bad "$p: check.sh exited ${r:-without finishing} (output $O/$p.out)"
    elif ! cmp -s $want $O/$p.out; then bad "$p: the output differs from $want"; diff $want $O/$p.out | head -20
    else ok "$p: check.sh prints $want"; fi
done
[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
