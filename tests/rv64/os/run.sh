#!/bin/sh
# tests/rv64/os/run.sh - suite rv64os: trinix on trivm's RV64 core
# (docs/ARCH-PORT.md). The kernel built for riscv64 (make buildkernel TARGET=riscv64)
# boots under `trivm -m rv64` to its banner; without a disk it stops
# with "disk" at the file system. The binary TFS (tfs mkfs8) round-trips
# a file on the host; trinix mounts such an image (MACHINE=riscv64 os/mkdisk.sh),
# reads a file the host put there and writes one the host reads back;
# then init, sh and a handful of programs run a session. After a power
# loss the next boot runs /sbin/fsck; on a damaged disk it prints the
# report the host's tfs fsck prints, repairs, and init reboots. Last,
# sqlite3 runs tests/sqlite's scripts with the host's output.
cd "$(dirname "$0")/../../.."
O=out/test-rv64os
mkdir -p $O
K=out/riscv64/kernel.elf
[ -f $K ] || { echo "FAIL rv64os: no $K (make buildkernel TARGET=riscv64)"; exit 1; }
fail=0
expect() {   # expect FILE REGEX: a line of the log matches
    if grep -q -- "$2" "$1"; then echo "ok   $2"; else echo "FAIL missing: $2"; fail=1; fi
}

# 1. the banner, with no disk
timeout -k 5 60 out/trivm -m rv64 --no-host-calls $K < /dev/null > $O/banner.log 2>&1
rc=$?
expect $O/banner.log "^trinix $(sed 's/[.]/[.]/g' os/release) - a Unix-like OS [(]riscv64[)]"
expect $O/banner.log 'firmware: trivm-rv64 .*134217728 bytes, 1 hart'
expect $O/banner.log '32768 frames'
expect $O/banner.log 'trinix panic: disk'
[ $rc -eq 99 ] || { echo "FAIL banner: exit $rc, not 99 (the panic)"; fail=1; }
[ $fail -eq 0 ] || { echo "--- console"; cat $O/banner.log; }

# 2. the binary TFS on the host: bytes in, the same bytes out
D=out/test-rv64os.img
T=out/tfs
head -c 20000 out/riscv64/bin/sh.elf > $O/blob
$T mkfs8 $O/small.img 512 36 && $T mkdir $O/small.img /a && $T put $O/small.img $O/blob /a/blob &&
    $T getb $O/small.img /a/blob $O/blob.back && cmp -s $O/blob $O/blob.back &&
    $T ls $O/small.img /a | grep -q ' 20000  blob$' && echo "ok   tfs mkfs8/put/getb/ls" ||
    { echo "FAIL tfs on a binary image"; fail=1; }
rm -f $O/small.img

# 3. trinix on a binary TFS: single-user sh (no login on riscv64 yet)
rm -f $D; MACHINE=riscv64 sh os/mkdisk.sh $D > $O/disk.log 2>&1 || { echo "FAIL mkdisk.sh"; cat $O/disk.log; exit 1; }
$T put $D tests/lib/autologin /etc/autologin     # login lets root in at once
printf 'from the host\n' > $O/hostfile
$T put $D $O/hostfile /etc/hostfile
boot() { timeout -k 5 120 out/trivm -m rv64 --no-host-calls -B single -d $D $K; }
printf 'cat /etc/hostfile\necho written by trinix > /root/note\nls /bin\nshutdown 0\n' | boot > $O/disk.log 2>&1
rc=$?
expect $O/disk.log 'root fs: 49152 blocks, 16398 inodes, clean'
expect $O/disk.log '^from the host'
expect $O/disk.log '^shutdown$'
expect $O/disk.log 'trinix: shutdown'
[ $rc -eq 0 ] || { echo "FAIL disk: exit $rc"; fail=1; }
[ "$($T cat $D /root/note)" = "written by trinix" ] && echo "ok   the host reads what trinix wrote" ||
    { echo "FAIL /root/note: '$($T cat $D /root/note)'"; fail=1; }
[ $fail -eq 0 ] || { echo "--- console"; cat $O/disk.log; }

# 4. a session in sh (tests/rv64/os/session.txt), multi-user: no /etc/rc
# and no login on riscv64 yet, so init starts sh on the console. All of
# the input is there at the start (as tests/os/run.sh does it): the tty
# keeps it until sh reads. With vmcheck: a frame written after it was
# freed (a page table still in satp, say) panics. Floating point: df -h,
# seq, printf, sort -n, fptest (libm, printf, strtod), scantest, and
# fpswitch (two processes in a floating-point loop while the timer
# switches between them and a third sends signals whose handler uses
# floating point: each result bit-identical to the loop run alone).
timeout -k 5 300 out/trivm -m rv64 --no-host-calls -B vmcheck -d $D $K < tests/rv64/os/session.txt > $O/session.raw 2>&1
rc=$?
# the console without ANSI codes and carriage returns
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' $O/session.raw > $O/session.log
L=$O/session.log
for want in '^hello riscv64$' '^one two$' '^three$' '^2 3 14 /tmp/f.txt$' '^shutdown$' '^/tmp/d$' \
    '^f.txt$' '^2$' '^i=3$' '^x=42$' '^big=1099511000000$' '^14$' '  PID  PPID  UID STATE' \
    ' -sh$' '^isa *: rv64imafd' '^script args: one two$' '^kernel.elf$' '^sh: nosuchcmd: command not found$' '^status=127$' \
    'vmcheck: free frames poisoned' 'trinix: shutdown' \
    '^/dev/disk  *[0-9.]*MB  *[0-9.]*MB  *[0-9.]*MB  *[0-9]*% /$' '^top in bytes$' '^0.50$' '^1.75$' '^2.00$' \
    '^2.500 0.1 1.234500e+03$' '^1.25 3.5 10 2e1 $' '^fptest ok$' '^scantest ok$' \
    '^signals handled: yes$' '^fpswitch ok$' 'inet 127.0.0.1  netmask 255.0.0.0' '^no-ethernet$' \
    '^screen ok stuffed$' 'hello: loaded; ' '^hello  *4096 ' 'hello: goodbye'; do
    expect $L "$want"
done
[ $rc -eq 0 ] || { echo "FAIL session: exit $rc"; fail=1; }
[ $fail -eq 0 ] || { echo "--- console"; cat $L; }

sh tests/lib/host-power.sh "$D" out/trivm -m rv64 --no-host-calls -c 4 out/riscv64/bios.elf || fail=1

# 5. power loss: a killed emulator leaves the disk not clean; at the next
# boot init runs /sbin/fsck -p before / is made writable (docs/OS.md
# "Boot"), and the file written before the loss is there. 6 (the boot's
# repair of a damaged disk) and 7 (sqlite) do not depend on it or on each
# other: the three run side by side, 5 and 6 on copies of the disk.
plain() { sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' "$1" > "$2"; }
# the boot after the loss runs fsck: minutes on a busy CI host
run() { timeout -k 5 600 out/trivm -m rv64 --no-host-calls -d $1 $K; }
drive() { timeout -k 5 600 python3 -I tests/lib/drive.py -t 500 -- out/trivm -m rv64 --no-host-calls -d $1 $K; }

part_powerloss() {
    img=$1
    fail=0
    printf 'mkdir -p /tmp/power-src/child /tmp/power-dst && echo survived > /tmp/power-dst/note && mv /tmp/power-src/child /tmp/power-dst/child && rmdir /tmp/power-src && echo written-now\n?^written-now\n!kill\n' | drive $img > $O/kill.raw 2>&1
    printf 'cat /tmp/power-dst/child/../note\nshutdown 0\n' | run $img > $O/powerloss.raw 2>&1
    plain $O/powerloss.raw $O/powerloss.log
    for want in 'NOT CLEAN (needs fsck), mounted read-only' '^init: / was not cleanly unmounted; checking it' \
        '^marked clean$' '^survived$' 'trinix: shutdown'; do
        expect $O/powerloss.log "$want"
    done
    $T fsck $img > $O/powerloss.fsck && grep -q '^file system marked clean' $O/powerloss.fsck &&
        echo "ok   clean on the host after the power loss" || { echo "FAIL: not clean after the power loss"; fail=1; }
    [ $fail -eq 0 ] || { echo "--- console"; cat $O/kill.raw $O/powerloss.log; }
    [ $fail -eq 0 ]
}

# 6. damage (tests/fsck/corrupt8.py, every kind at once) on a disk not
# cleanly unmounted: trinix's /sbin/fsck -p at boot prints the report the
# host's tfs fsck -y prints for the same image, init reboots after the
# repair, and the second boot comes up clean
part_damage() {
    img=$1
    fail=0
    F=$O/damaged.img
    cp $img $F
    $T mkdir $F /home/sub
    for i in 1 2 3 4 5 6 7 8 9; do
        head -c $((9000 + i * 700)) docs/OS.md > $O/f$i
        $T put $F $O/f$i /home/f$i
    done
    python3 -I tests/fsck/corrupt8.py $F unlinked free dup entry nlink inode pointer dotdot size lost unclean
    sh tests/fsck/dirs.sh "$F" riscv64 prepare || return 1
    cp $F $O/host.img
    $T fsck $O/host.img -y > $O/host.rep
    rc=$?
    [ $rc -eq 1 ] || { echo "FAIL host fsck -y: exit $rc"; fail=1; }
    printf '?trivm: reboot\n?remounted read-write\ncat /etc/hostfile\nshutdown 0\n' | drive $F > $O/repair.raw 2>&1
    rc=$?
    plain $O/repair.raw $O/repair.log
    sed -n '/^file system not marked clean/,/^marked clean/p' $O/repair.log > $O/guest.rep
    if [ -s $O/guest.rep ] && cmp -s $O/host.rep $O/guest.rep; then
        echo "ok   /sbin/fsck -p at boot reports what tfs fsck -y does ($(grep -c '\[' $O/host.rep) repairs)"
    else
        echo "FAIL the reports differ"; diff $O/host.rep $O/guest.rep; fail=1
    fi
    for want in 'NOT CLEAN (needs fsck)' '^init: the file system was repaired; rebooting' '\[trivm: reboot\]' \
        'root fs: 49152 blocks, 16398 inodes, clean, mounted read-only' '^from the host$' 'trinix: shutdown'; do
        expect $O/repair.log "$want"
    done
    [ $rc -eq 0 ] || { echo "FAIL repair boot: exit $rc"; fail=1; }
    $T fsck $F > $O/repair.fsck && grep -q 'in use; clean$' $O/repair.fsck &&
        echo "ok   the repaired disk is clean on the host" || { echo "FAIL: the repaired disk"; cat $O/repair.fsck; fail=1; }
    sh tests/fsck/dirs.sh "$F" riscv64 verify &&
        echo "ok   guest fsck -p restores .. and reconnects an orphan subtree" ||
        { echo "FAIL guest directory repair"; fail=1; }
    [ $fail -eq 0 ] || { echo "--- console"; cat $O/repair.log; }
    [ $fail -eq 0 ]
}

# 7. sqlite3 (ports/sqlite) runs tests/sqlite's scripts as the host's
# sqlite3 does, and the host reads the database file trinix wrote
# (skipped without a host sqlite3, as suite sqlite)
part_sqlite() {
    fail=0
    HSQ=out/sqlite3-host      # ports/sqlite built for the host: the same version
    if [ -x $HSQ ]; then
        Q=$O/sqlite.img
        rm -f $Q; MACHINE=riscv64 sh os/mkdisk.sh $Q > $O/sqdisk.log 2>&1 || { echo "FAIL mkdisk.sh for sqlite"; fail=1; }
        rm -f $O/sq-host.db
        for s in 1-create 2-reopen; do
            $T put $Q tests/sqlite/$s.sql /tmp/$s.sql
            $HSQ $O/sq-host.db < tests/sqlite/$s.sql > $O/sq-$s.want 2>&1
        done
        printf 'sqlite3 /tmp/t.db < /tmp/1-create.sql > /tmp/1-create.out 2>&1\nsqlite3 /tmp/t.db < /tmp/2-reopen.sql > /tmp/2-reopen.out 2>&1\nshutdown 0\n' |
            timeout -k 5 300 out/trivm -m rv64 --no-host-calls -B single -d $Q $K > $O/sqlite.log 2>&1
        for s in 1-create 2-reopen; do
            $T cat $Q /tmp/$s.out > $O/sq-$s.got
            if cmp -s $O/sq-$s.got $O/sq-$s.want; then echo "ok   sqlite $s as the host's sqlite3"
            else echo "FAIL sqlite $s"; diff $O/sq-$s.got $O/sq-$s.want | head; fail=1; fi
        done
        $T getb $Q /tmp/t.db $O/sq-t.db
        if [ "$($HSQ $O/sq-t.db 'pragma integrity_check;')" = ok ] && $HSQ $O/sq-t.db .dump > $O/sq-a.dump &&
           $HSQ $O/sq-host.db .dump > $O/sq-b.dump && cmp -s $O/sq-a.dump $O/sq-b.dump; then
            echo "ok   the host's sqlite3 reads trinix's database"
        else echo "FAIL sqlite: the database file"; fail=1; fi
        rm -f $Q
    fi
    [ $fail -eq 0 ]
}

cp $D $O/powerloss-base.img
cp $D $O/damage-base.img
( part_powerloss $O/powerloss-base.img > $O/powerloss.out 2>&1; echo $? > $O/powerloss.rc ) &
p5=$!
( part_damage $O/damage-base.img > $O/damage.out 2>&1; echo $? > $O/damage.rc ) &
p6=$!
( part_sqlite > $O/sqlite.out 2>&1; echo $? > $O/sqlite.rc ) &
p7=$!
trap 'kill $p5 $p6 $p7 2>/dev/null; wait $p5 $p6 $p7 2>/dev/null' INT TERM
wait $p5 $p6 $p7
trap - INT TERM
for n in powerloss damage sqlite; do
    cat $O/$n.out
    read r < $O/$n.rc
    [ "$r" -eq 0 ] || fail=1
done
rm -f $O/powerloss-base.img $O/damage-base.img $O/damaged.img $O/host.img $O/sqlite.img
[ $fail -eq 0 ] && echo "rv64os: passed"
exit $fail
