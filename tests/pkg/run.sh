#!/bin/sh
# tests/pkg/run.sh [trivm|riscv64] - packages (docs/PKG.md) inside
# trinix: the default packages are on a new disk (install.sh staged
# them); pkg update fetches and checks the signed index from the mock
# mirror.trinixos.com (a copy of out/mirror served by the host); pkg
# installs a program and one with data, they run, and remove takes one
# away; a changed index whose signature does not check is refused; a
# new revision on the mirror is taken by pkg upgrade (its first download
# breaks off half way and is tried again); lua, a port that is
# only a package, runs tests/pkg/lua-check.lua as the host's build of
# the same sources does. On trivm it first
# runs tests/pkg/host.sh (dependencies, links, releases, the lock).
#
# The host acts between the guest's steps: the guest waits for a file
# the host puts on the mirror (ready2, ready3), the host for the
# guest's marker lines on the console. PKG_PART=main leaves the 8 MiB
# bigpkg install out, =big runs just that in a boot of its own (suite
# pkgbig, rv64pkgbig on riscv64); unset, both in one boot.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) B=pkg; emu=""; boot=out/bios.trx ;;
riscv64) B=rv64pkg; emu="-m rv64 --no-host-calls"; boot=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
PART=${PKG_PART:-all}
case $PART in
all|main) N=$B ;;
big) N=${B}big ;;
*) echo "FAIL $B: PKG_PART is all, main or big"; exit 2 ;;
esac
O=out/test-$N
D=$O.img
R=$(cat os/release)
rm -rf $O
mkdir -p $O
[ -f out/mirror/releases/$R/$M/index ] || { echo "FAIL $N: no out/mirror (make mirror)"; exit 1; }
hostfail=0
[ $M = trivm ] && [ $PART != big ] && { sh tests/pkg/host.sh || hostfail=1; }   # pkg's bookkeeping, once, on the host
cp -R out/mirror $O/mirror
if [ $PART != main ]; then
    # bigpkg: an 8 MiB high-entropy ASCII file, large enough that holding the
    # package, its tar and its members in memory at once would exceed the
    # heap limit checked below; the package format is unchanged. base64 of
    # 6 MiB of random bytes is 8 MiB of such ASCII.
    python3 - "$O/bigblob" <<'PYBIG'
import base64, random, sys
r = random.Random(123456)
open(sys.argv[1], "wb").write(base64.b64encode(r.randbytes(6 * 1024 * 1024)))
PYBIG
    mkdir -p $O/recipes
    cp pkg/recipes/*.recipe $O/recipes/
    sed "s/@N@/$N/g" tests/pkg/bigpkg.recipe > $O/recipes/bigpkg.recipe
    python3 pkg/mkmirror.py --machine $M $O/mirror $O/recipes > $O/bigpkg-mkmirror.log 2>&1 || { echo "FAIL $N: bigpkg mkmirror"; cat $O/bigpkg-mkmirror.log; exit 1; }
fi
TRINIX_NO_TRILM=1 MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs put $D tests/pkg/lua-check.lua /root/lua-check.lua
python3 -I tests/lib/httpdir.py $O/mirror > $O/port &
srv=$!
guest=
trap 'kill $srv $guest 2>/dev/null; wait $srv 2>/dev/null; rm -f $D $D.new' EXIT
i=0
while [ ! -s $O/port ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
PORT=$(cat $O/port)
printf 'mirror http://mirror.trinixos.com:%s/\n' $PORT > $O/pkg.conf
out/tfs put $D $O/pkg.conf /etc/pkg.conf
U=http://mirror.trinixos.com:$PORT
if [ $PART = big ]; then
    cat > $O/input <<'EOI'
pkg update; echo "update status $?"
?^update status
env TY_GCSTATS=1 pkg install bigpkg 2>/tmp/big.stats; echo "big install status $?"
wc -c < /pkg/share/bigpkg/blob 2>/dev/null
cat /tmp/big.stats
?^big install status
shutdown 0
EOI
else
    cat > $O/input <<EOI
pkg list; echo LIST""-DEFAULT
?^LIST-DEFAULT
screen -v
pkg update
pkg search
pkg install fortune hello; echo "install status \$?"
?^install status
hello; hello trinix; fortune 1
pkg info fortune
pkg install lua && lua -e 'local t = {} for i = 1, 6 do t[i] = i * 7 end print("lua says " .. t[6], _VERSION)'; echo "lua status \$?"
?^lua status
lua lua-check.lua > /tmp/lc.txt 2>&1; tail -1 /tmp/lc.txt; echo "lc status \$?"
?^lc status
EOI
    if [ $PART = all ]; then
        cat >> $O/input <<'EOI'
env TY_GCSTATS=1 pkg install bigpkg 2>/tmp/big.stats; echo "big install status $?"
wc -c < /pkg/share/bigpkg/blob 2>/dev/null
cat /tmp/big.stats
?^big install status
EOI
    fi
    cat >> $O/input <<EOI
pkg remove hello; hello; echo "after remove \$?"
?^after remove
pkg list; echo PHASE1""-DONE
?^PHASE1-DONE
while ! wget -q -O /dev/null $U/ready2; do sleep 1; done; pkg update; echo "tampered status \$?"
?^tampered status
while ! wget -q -O /dev/null $U/ready3; do sleep 1; done; pkg update; pkg upgrade; pkg list; echo PHASE3""-DONE
?^PHASE3-DONE
pkg remove fortune; pkg gc; pkg list; echo ALL""-DONE
?^ALL-DONE
shutdown 0
EOI
fi
timeout 1500 python3 -I tests/lib/drive.py -t 1400 -- out/trivm $emu -n -d $D $boot < $O/input > $O/console.raw 2>&1 &
guest=$!
seen() { sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' $O/console.raw | grep -q "^$1"; }
wait_for() {   # wait_for MARK: the guest printed it (or ended)
    while ! seen "$1"; do kill -0 $guest 2>/dev/null || return 1; sleep 1; done
}
fail=$hostfail
if [ $PART != big ]; then
    # phase 2: an index that no longer matches its signature
    if wait_for PHASE1-DONE; then
        I=$O/mirror/releases/$R/$M/index
        cp $I $O/index.good
        sed 's/a saying about/a SAYING about/' $O/index.good > $I
        touch $O/mirror/ready2
    fi
    # phase 3: the good index back, then fortune's next revision
    if wait_for "tampered status"; then
        cp $O/index.good $O/mirror/releases/$R/$M/index
        mkdir -p $O/recipes
        cp pkg/recipes/*.recipe $O/recipes/
        sed 's/^revision = 1$/revision = 2/' pkg/recipes/fortune.recipe > $O/recipes/fortune.recipe
        python3 pkg/mkmirror.py --machine $M $O/mirror $O/recipes > $O/mkmirror.log 2>&1 || { echo "FAIL $N: mkmirror"; cat $O/mkmirror.log; }
        # its first download breaks off half way: pkg tries again (tests/lib/httpdir.py)
        fh=$(awk '$1 == "package" { p = $2 } p == "fortune" && $1 == "file" { print $2 }' $O/mirror/releases/$R/$M/index)
        printf '/files/%s.tpk 1\n' "$fh" > $O/mirror/.flaky
        touch $O/mirror/ready3
    fi
fi
wait $guest
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console.raw > $O/console.log
L=$O/console.log
[ $rc -eq 0 ] || { echo "FAIL $N: guest exited $rc (log $L)"; fail=1; }
check() {   # check LABEL REGEX
    if grep -q -- "$2" $L; then echo "ok   $N: $1"; else echo "FAIL $N: $1 (no '$2' in $L)"; fail=1; fi
}
if [ $PART != big ]; then
    check "default packages on the disk" '^kilo 0.0.1-1$'
    check "screen from /pkg/bin" '^Screen version 4.09.01'
    check "update checks the signed index" "^pkg: $R/$M: [0-9]* packages (serial [0-9]*)$"
    check "search" '^  hello 1.0-1  says hello'
    check "install from the mirror" '^pkg: installed fortune 1.0-1$'
    check "a program" '^hello, world$'
    check "with an argument" '^hello, trinix$'
    check "a program and its data" '^A balanced ternary digit is -1, 0 or +1'
    check "info" '^license:   Apache-2.0$'
    check "lua, a port as a package" '^lua says 42	Lua 5.4$'
    # lua-check.lua: the same lines as Lua built from ports/lua by the host's cc
    if ${CC:-cc} -O1 -w -DLUA_USE_POSIX -DLUA_TMPNAMTEMPLATE=\"$O/lua_XXXXXX\" -o $O/hostlua $(ls ports/lua/*.c | grep -v luac.c) -lm 2> $O/hostlua.err; then
        want=$($O/hostlua tests/pkg/lua-check.lua | tail -1)
        check "lua-check.lua as the host's Lua ($want)" "^$want\$"
    else
        echo "FAIL $N: the host's Lua (ports/lua) did not build: $(head -3 $O/hostlua.err)"; fail=1
    fi
fi
if [ $PART = big ]; then
    check "update checks the signed index" '^update status 0$'
fi
if [ $PART != main ]; then
    check "large package installs" '^big install status 0$'
    check "large package contents" "^8388608$"
    peak=$(sed -n 's/^gc: .* peak \([0-9][0-9]*\) trytes.*/\1/p' $L | tail -1)
    [ -n "$peak" ] && [ "$peak" -lt 3000000 ] && echo "ok   $N: bigpkg install peak $peak trytes (< 3000000)" ||
        { echo "FAIL $N: bigpkg install peak ${peak:-?} trytes"; fail=1; }
fi
if [ $PART != big ]; then
    check "remove" '^pkg: removed hello 1.0-1$'
    check "removed means gone" '^after remove 127$'
    check "a tampered index is refused" "the index's signature does not check"
    check "and nothing is taken from it" '^tampered status 1$'
    n1=$(grep -o "packages (serial [0-9]*)" $L | head -1 | tr -dc 0-9)
    n2=$(grep -o "packages (serial [0-9]*)" $L | tail -1 | tr -dc 0-9)
    [ -n "$n1" ] && [ "$n2" = $((n1 + 1)) ] && echo "ok   $N: a new revision: serial $n1 -> $n2" ||
        { echo "FAIL $N: the serial did not grow by one ($n1 -> $n2)"; fail=1; }
    check "a download that breaks off is tried again" 'fortune: .*trying again (2 of 3)$'
    check "upgrade" '^pkg: installed fortune 1.0-2$'
    check "remove and gc" '^ALL-DONE'
fi
[ $fail -eq 0 ] || tail -40 $L
[ $fail -eq 0 ] && rm -rf $O
exit $fail
