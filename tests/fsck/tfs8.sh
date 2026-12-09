#!/bin/sh
# tests/fsck/tfs8.sh - tfs fsck and tfs grow on the binary TFS (tfs
# mkfs8, the disk of trinix on riscv64): each kind of damage of
# tests/fsck/corrupt8.py is found (exit 4, its message), repaired (-y,
# exit 1), and the repaired image is clean on a second run; all of them
# at once too. Then grow: the bitmap gets more blocks, the first data
# blocks move, the files stay. Part of the fsck suite (tests/fsck/run.sh).
cd "$(dirname "$0")/../.."
O=out/test-fsck8
T=out/tfs
rm -rf $O && mkdir -p $O
fail=0
B=$O/base.img
$T mkfs8 $B 4096 256 && $T mkdir $B /home && $T mkdir $B /home/sub || { echo "FAIL fsck8: mkfs8"; exit 1; }
for i in 1 2 3 4 5 6 7 8 9; do
    head -c $((9000 + i * 700)) docs/OS.md > $O/f$i
    $T put $B $O/f$i /home/f$i
done
$T fsck $B > $O/log || { echo "FAIL fsck8: a fresh image is not clean"; cat $O/log; fail=1; }

# check KIND MESSAGE: damage a copy, find it, repair it, clean again
check() {
    I=$O/$1.img
    cp $B $I
    python3 -I tests/fsck/corrupt8.py $I $1 || { echo "FAIL fsck8 $1: corrupt8.py"; fail=1; return; }
    $T fsck $I > $O/$1.1; rc=$?
    [ $rc -eq 4 ] || { echo "FAIL fsck8 $1: check exit $rc, not 4"; cat $O/$1.1; fail=1; }
    grep -q -- "$2" $O/$1.1 || { echo "FAIL fsck8 $1: no '$2'"; cat $O/$1.1; fail=1; }
    $T fsck $I -y > $O/$1.2; rc=$?
    [ $rc -eq 1 ] || { echo "FAIL fsck8 $1: repair exit $rc, not 1"; cat $O/$1.2; fail=1; }
    $T fsck $I > $O/$1.3 && grep -q '^file system marked clean' $O/$1.3 && grep -q 'in use; clean$' $O/$1.3 ||
        { echo "FAIL fsck8 $1: not clean after the repair"; cat $O/$1.3; fail=1; }
}
check unlinked 'is not in any directory'
check free 'blocks in use are marked free'
check entry 'names a free or invalid inode 999999'
check nlink 'inode 1: link count 6, should be 3'
check inode 'bad type 9'
check pointer 'outside the data area'
check dotdot '".." is 1, the parent is'
check size 'impossible size -5'
check dup 'is used by inodes'
check lost '3 blocks marked in use belong to no file'
# the inode that claimed the block second got a copy: /home/f4 is whole
$T cat $O/dup.img /home/f4 | cmp -s - $O/f4 || { echo "FAIL fsck8: /home/f4 changed in the repair"; fail=1; }
n=$(sed -n 's/.*moved to \/lost+found\/\(#[0-9]*\).*/\1/p' $O/unlinked.2)
$T cat $O/unlinked.img "/lost+found/$n" | cmp -s - $O/f1 || { echo "FAIL fsck8: /home/f1 not in /lost+found ($n)"; fail=1; }
# not cleanly unmounted, no damage: nothing to repair, -y marks it clean
cp $B $O/unclean.img && python3 -I tests/fsck/corrupt8.py $O/unclean.img unclean
$T fsck $O/unclean.img > $O/unclean.1 && grep -q '^file system not marked clean' $O/unclean.1 &&
    $T fsck $O/unclean.img -y > $O/unclean.2 && grep -q '^marked clean' $O/unclean.2 &&
    $T fsck $O/unclean.img | grep -q '^file system marked clean' || { echo "FAIL fsck8: the clean flag"; fail=1; }
# all at once
cp $B $O/all.img
python3 -I tests/fsck/corrupt8.py $O/all.img unlinked free dup entry nlink inode pointer dotdot size lost unclean
$T fsck $O/all.img > $O/all.1; r1=$?
$T fsck $O/all.img -y > $O/all.2; r2=$?
$T fsck $O/all.img > $O/all.3; r3=$?
[ $r1 -eq 4 ] && [ $r2 -eq 1 ] && [ $r3 -eq 0 ] && grep -q 'in use; clean$' $O/all.3 ||
    { echo "FAIL fsck8 all: exits $r1 $r2 $r3"; cat $O/all.2 $O/all.3; fail=1; }
[ $fail -eq 0 ] && echo "ok   fsck8: every damage found, repaired, clean on a second run; all at once too"

# grow past 4096 blocks: 3 bitmap blocks instead of 1
g=0
$T grow $B 10000 > $O/grow.log && grep -q '4096 -> 10000 blocks (2 more bitmap blocks, [1-9][0-9]* data blocks moved)' $O/grow.log ||
    { echo "FAIL fsck8: grow"; cat $O/grow.log; g=1; }
$T fsck $B > $O/grow.1 && grep -q '/9724 data blocks in use; clean' $O/grow.1 ||
    { echo "FAIL fsck8: not clean after grow"; cat $O/grow.1; g=1; }
for i in 1 5 9; do $T cat $B /home/f$i | cmp -s - $O/f$i || { echo "FAIL fsck8: /home/f$i changed in grow"; g=1; }; done
[ $g -eq 0 ] && echo "ok   fsck8: grow 4096 -> 10000 blocks, clean, the files kept"
cp "$B" "$O/dirs.img" && sh tests/fsck/dirs.sh "$O/dirs.img" riscv64 host || fail=1
[ $fail -eq 0 ] && [ $g -eq 0 ] && rm -rf $O
[ $fail -eq 0 ] && [ $g -eq 0 ]
