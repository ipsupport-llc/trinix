#!/bin/sh
# tests/newfs_msdos/run.sh - suite newfsmsdos: newfs_msdos(8), built for
# the host, on image files: the layout (-n), a too-small device refused,
# and filesystems the host's own checker (fsck_msdos or fsck.fat, when it
# has one) and trinix's bootfat(8) read and write (put, ls, get, rm).
set -u
cd "$(dirname "$0")/../.."
O=out/test-newfsmsdos
rm -rf $O
mkdir -p $O
trap 'rm -f $O/*.img' EXIT INT TERM
CC=${CC:-cc}
$CC -std=c11 -Wall -Wextra -Werror -o $O/newfs_msdos os/sbin/newfs_msdos.c || exit 1
$CC -std=c11 -Wall -Wextra -Werror -o $O/bootfat os/sbin/bootfat.c || exit 1

fail=0
ok() { echo "ok   newfsmsdos: $1"; }
bad() { echo "FAIL newfsmsdos: $1"; fail=1; }

FSCK=
for f in fsck_msdos fsck.fat fsck.vfat; do command -v $f >/dev/null && { FSCK=$f; break; }; done

check() {   # check IMG: the host's checker finds it clean, when it has one
    if [ -n "$FSCK" ]; then
        $FSCK -n "$1" > $O/fsck.log 2>&1 </dev/null
        grep -Ev "Warning: [0-9]+ files" $O/fsck.log | grep -Eq "Warning|error|invalid|corrupt|Fix" &&
            { bad "$FSCK on $2 (see $O/fsck.log)"; return 1; }
        ok "$FSCK finds $2 clean"
    else
        echo "skip newfsmsdos: no host fsck for $2"
    fi
}

# the dry run prints the layout and writes nothing
python3 -c "open('$O/dry.img', 'wb').truncate(64 * 1024 * 1024)"
sum0=$(shasum -a 256 $O/dry.img | cut -c1-64)
$O/newfs_msdos -n -L DRYRUN $O/dry.img > $O/dry.log || { bad "-n failed"; cat $O/dry.log; }
grep -q 'FAT32, 1 sectors a cluster' $O/dry.log && ok "-n prints the layout" || bad "-n output ($O/dry.log)"
[ "$(shasum -a 256 $O/dry.img | cut -c1-64)" = "$sum0" ] && ok "-n writes nothing" || bad "-n changed the image"

# below FAT32's smallest cluster count: refused, nothing written
python3 -c "open('$O/small.img', 'wb').truncate(30 * 1024 * 1024)"
if $O/newfs_msdos $O/small.img > $O/small.log 2>&1; then bad "a 30 MB device was not refused"; else
    grep -q 'at least 65525' $O/small.log && ok "a too-small device is refused with its count" || bad "refusal message ($O/small.log)"
fi

# three sizes (the cluster-size table's branches), each checked
for mb in 64 400 300; do
    python3 -c "open('$O/f$mb.img', 'wb').truncate($mb * 1024 * 1024)"
    $O/newfs_msdos -L TESTVOL $O/f$mb.img > $O/f$mb.log || { bad "mkfs ${mb}MB"; cat $O/f$mb.log; continue; }
    check $O/f$mb.img "${mb}MB"
done

# bootfat reads and writes what newfs_msdos made: put, ls, get, rm
img=$O/f64.img
echo "fat works" > $O/want.txt
$O/bootfat -f $img put HELLO.TXT $O/want.txt || bad "bootfat put"
$O/bootfat -f $img ls > $O/ls.log; grep -q ' HELLO\.TXT' $O/ls.log && ok "bootfat ls" || bad "bootfat ls ($O/ls.log)"
$O/bootfat -f $img get hello.txt $O/got.txt && cmp -s $O/want.txt $O/got.txt && ok "bootfat get (any case)" || bad "bootfat get"
$O/bootfat -f $img rm HELLO.TXT || bad "bootfat rm"
# the label is where a reader looks for it
python3 - $O/f300.img <<'PY' && ok "the volume label in the root directory and the BPB" || bad "the volume label"
import sys
d = open(sys.argv[1], "rb")
b = d.read(512)
assert b[11:13] == (512).to_bytes(2, "little") and b[16] == 2 and b[510:] == b"\x55\xaa"
rsvd = int.from_bytes(b[14:16], "little"); nf = b[16]
fsz = int.from_bytes(b[36:40], "little"); spc = b[13]
assert b[48:50] == (1).to_bytes(2, "little") and b[50:52] == (6).to_bytes(2, "little")
assert b[82:90] == b"FAT32   " and b[71:82].rstrip() == b"TESTVOL"
f = d.read(512); assert f[:4] == b"RRaA" and f[484:488] == b"rrAa" and f[508:512] == b"\x00\x00\x55\xaa", "FSInfo"
d.seek((rsvd + nf * fsz) * 512)
root = d.read(spc * 512)
assert root[:11].rstrip() == b"TESTVOL" and root[11] == 8, "label entry"
assert not any(root[32:]), "the root is empty but for the label"
PY
exit $fail
