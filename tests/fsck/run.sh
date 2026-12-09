#!/bin/sh
# tests/fsck/run.sh - fsck finds nothing on a fresh image, finds and
# repairs deliberate damage, and the repaired image is clean again.
cd "$(dirname "$0")/../.."
D=out/test-fsck.img
sh os/mkdisk.sh $D 39366 >/dev/null || exit 1
fail=0
out/tfs fsck $D > out/test-fsck.log || { echo "FAIL fsck: fresh image not clean"; cat out/test-fsck.log; fail=1; }
inum=$(out/tfs ls $D /etc | awk '$NF == "motd" { print $1 }')
python3 -I tests/fsck/corrupt.py $D $inum > /dev/null || { echo "FAIL fsck: corrupt.py"; exit 1; }
out/tfs fsck $D > out/test-fsck.log; rc=$?
[ $rc -eq 4 ] || { echo "FAIL fsck: damage not reported (rc $rc)"; fail=1; }
for w in "not in any directory" "link count" "marked free"; do
    grep -q "$w" out/test-fsck.log || { echo "FAIL fsck: missing '$w'"; fail=1; }
done
out/tfs fsck $D -y > out/test-fsck.log; rc=$?
[ $rc -eq 1 ] || { echo "FAIL fsck: repair rc $rc"; cat out/test-fsck.log; fail=1; }
out/tfs fsck $D > out/test-fsck.log || { echo "FAIL fsck: not clean after repair"; cat out/test-fsck.log; fail=1; }
out/tfs cat $D /lost+found/#$inum | grep -q trinix || { echo "FAIL fsck: lost file not in /lost+found"; fail=1; }
# a bigger disk: the bitmap grows into the first data blocks, which move
sum1=$(out/tfs cat $D /etc/profile | cksum)
out/tfs grow $D 59049 > out/test-fsck.log || { echo "FAIL fsck: grow"; cat out/test-fsck.log; fail=1; }
out/tfs fsck $D > out/test-fsck.log || { echo "FAIL fsck: not clean after grow"; cat out/test-fsck.log; fail=1; }
grep -q "/57319 data blocks" out/test-fsck.log || { echo "FAIL fsck: grow did not add the blocks"; fail=1; }
[ "$(out/tfs cat $D /etc/profile | cksum)" = "$sum1" ] || { echo "FAIL fsck: a file changed in grow"; fail=1; }
# a block used by two files (/etc/profile's first pointer names /etc/hosts'
# first block): the later claim, profile's, gets a copy; hosts stays whole
a=$(out/tfs ls $D /etc | awk '$NF == "hosts" { print $1 }')
b=$(out/tfs ls $D /etc | awk '$NF == "profile" { print $1 }')
sum2=$(out/tfs cat $D /etc/hosts | cksum)
python3 -I tests/fsck/corrupt.py $D dup $a $b
out/tfs fsck $D > out/test-fsck.log; rc=$?
[ $rc -eq 4 ] && grep -q "is used by inodes $a and $b" out/test-fsck.log || { echo "FAIL fsck: dup not found ($rc)"; cat out/test-fsck.log; fail=1; }
out/tfs fsck $D -y > out/test-fsck.log; rc=$?
[ $rc -eq 1 ] || { echo "FAIL fsck: dup repair rc $rc"; cat out/test-fsck.log; fail=1; }
out/tfs fsck $D > out/test-fsck.log || { echo "FAIL fsck: not clean after the dup repair"; cat out/test-fsck.log; fail=1; }
[ "$(out/tfs cat $D /etc/hosts | cksum)" = "$sum2" ] || { echo "FAIL fsck: /etc/hosts changed in the dup repair"; fail=1; }
sh tests/fsck/dirs.sh "$D" trivm host || fail=1
rm -f $D
[ $fail -eq 0 ] && echo "ok   fsck (clean image, damage found, repaired, lost file in /lost+found, grow, a block used twice)"
# the binary TFS (riscv64's disk)
sh tests/fsck/tfs8.sh || fail=1
exit $fail
