#!/bin/sh
# tests/games/run.sh [trivm|riscv64] - suite games (rv64games on
# riscv64): the package games (pkg/src/games, games(1)) installs from a
# copy of out/mirror the host serves; guess, hangman and tictactoe,
# seeded by GAMES_SEED and fed the same lines, print exactly what
# CPython prints running the same sources (Tryton's random is
# CPython's); the full-screen games refuse to run without a terminal,
# and mines refuses an unknown level.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=games; emu="-n"; boot=out/bios.trx ;;
riscv64) N=rv64games; emu="-m rv64 --no-host-calls -n"; boot=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p $O
R=$(cat os/release)
[ -f out/mirror/releases/$R/$M/index ] || { echo "FAIL $N: no out/mirror (make mirror)"; exit 1; }
cp -R out/mirror $O/mirror
python3 -I tests/lib/httpdir.py $O/mirror > $O/mport &
msrv=$!
trap 'kill $msrv 2>/dev/null; wait $msrv 2>/dev/null' EXIT INT TERM
TRINIX_NO_TRILM=1 MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
i=0
while [ ! -s $O/mport ] && [ $i -lt 600 ]; do kill -0 $msrv 2>/dev/null || break; sleep 0.1; i=$((i + 1)); done
[ -s $O/mport ] || { echo "FAIL $N: the host's mirror did not start"; exit 1; }
printf 'mirror http://mirror.trinixos.com:%s/\n' $(cat $O/mport) > $O/pkg.conf
out/tfs put $D $O/pkg.conf /etc/pkg.conf
# the same lines for both sides: a lost guess, a won and a lost hangman
# (upper case too), a tictactoe the machine wins
printf '50\n25\n75\nx\n12\n37\n62\n88\n6\n18\n31\n' > $O/guess.in
printf 'e\nA\nt\nr\ni\nn\no\ns\nk\ny\nb\nd\n' > $O/hangman.in
printf 'z\nq\n' > $O/hangman2.in
printf '1 1\n9 9\n3 3\n1 3\n2 1\n3 2\n' > $O/tictactoe.in
for g in guess hangman hangman2 tictactoe; do out/tfs put $D $O/$g.in /tmp/$g.in; done
fail=0
for g in guess hangman hangman2 tictactoe; do
    src=${g%2}
    GAMES_SEED=7 python3 -I pkg/src/games/$src.ty < $O/$g.in > $O/$g.want 2>&1
    echo "status $?" >> $O/$g.want
done
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console.raw 2>&1 <<'EOS'
pkg update > /dev/null; pkg install games; echo "install status $?"
?^install status
for g in guess hangman hangman2 tictactoe; do s=${g%2}; GAMES_SEED=7 $s < /tmp/$g.in > /tmp/$g.out 2>&1; echo "status $?" >> /tmp/$g.out; done; echo PLAYED
?^PLAYED
for g in guess hangman hangman2 tictactoe; do echo "BEGIN-$g"; cat /tmp/$g.out; echo "END-$g"; done
?^END-tictactoe
for g in snake mines 2048; do $g < /dev/null > /tmp/$g.err 2>&1; echo "$g refuses $? $(grep -c 'needs a terminal' /tmp/$g.err)"; done
?^2048 refuses
mines bogus < /dev/null > /dev/null 2>&1; echo "bad level $?"
?^bad level
man games | grep -c 'never a mine'
shutdown 0
EOS
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' $O/console.raw > $O/console.log
L=$O/console.log
grep -q '^install status 0$' $L || { echo "FAIL $N: pkg install games"; fail=1; }
for g in guess hangman hangman2 tictactoe; do
    sed -n "/^BEGIN-$g\$/,/^END-$g\$/p" $L | sed '1d;$d' > $O/$g.got
    if cmp -s $O/$g.want $O/$g.got; then :; else echo "FAIL $N: $g differs from CPython (diff $O/$g.want $O/$g.got)"; fail=1; fi
done
for g in snake mines 2048; do
    grep -q "^$g refuses 1 1\$" $L || { echo "FAIL $N: $g without a terminal"; fail=1; }
done
grep -q '^bad level 2$' $L || { echo "FAIL $N: mines with an unknown level"; fail=1; }
grep -q '^1$' $L || { echo "FAIL $N: games(1) is not installed"; fail=1; }
[ $fail -eq 0 ] && echo "ok   $N (pkg install games; guess, hangman, tictactoe print what CPython prints; the full-screen games want a terminal; games(1))"
[ $fail -eq 0 ]
