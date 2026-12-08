#!/bin/sh
# tests/zip/run.sh - gzip, bzip2, tar z/j and the checksums inside
# trinix, and the byte view (<tbytes.h>) against the host's own gzip,
# bzip2 and shasum: files go both ways through tfs putb/getb.
cd "$(dirname "$0")/../.."
fail=0
D=out/test-zip.img
W=out/test-zip
rm -rf $W && mkdir -p $W
sh os/mkdisk.sh $D >/dev/null
out/tfs put $D tests/lib/autologin /etc/autologin
for i in $(seq 1 200); do
    echo "line $i: The quick brown fox jumps over the lazy dog. Съешь же ещё этих мягких французских булок."
done > $W/t.txt
# bzip2's fallback sort: a block under 10000 bytes, and a repetitive
# one that runs the main sort out of budget
head -c 6000 $W/t.txt > $W/small.txt
for i in $(seq 1 700); do echo "All work and no play makes Jack a dull boy."; done > $W/rep.txt
gzip -c $W/t.txt > $W/host.gz
bzip2 -c $W/t.txt > $W/host.bz2
# bytes no text has (invalid and cut UTF-8): gzip.c's own byte view must
# decode them as libc's tb_write (bzip2) does
python3 -c 'import random,sys; random.seed(5); sys.stdout.buffer.write(bytes(random.randrange(256) for _ in range(30000)) + bytes([0xe0, 0x80, 0xf0, 0x90, 0x80, 0xc3]))' > $W/r.bin
gzip -c $W/r.bin > $W/r.gz
bzip2 -c $W/r.bin > $W/r.bz2
want=$(shasum -a 256 $W/t.txt | cut -c1-64)
out/tfs put $D $W/t.txt /tmp/t.txt
out/tfs put $D $W/small.txt /tmp/small.txt
out/tfs put $D $W/rep.txt /tmp/rep.txt
out/tfs putb $D $W/host.gz /tmp/host.gz
out/tfs putb $D $W/host.bz2 /tmp/host.bz2
out/tfs putb $D $W/r.gz /tmp/r.gz
out/tfs putb $D $W/r.bz2 /tmp/r.bz2
got=$(timeout -k 10 600 out/trivm -d $D out/bios.trx 2>&1 <<'EOS'
cd /tmp
gzip -k t.txt && gzip -t t.txt.gz && echo GZ-MADE
bzip2 -k t.txt && bzip2 -t t.txt.bz2 && echo BZ-MADE
cp /bin/cat c1; cp /bin/cat c2
gzip c1 && gunzip c1.gz && cmp c1 /bin/cat && echo GZ-BINARY
bzip2 c2 && bunzip2 c2.bz2 && cmp c2 /bin/cat && echo BZ-BINARY
zcat host.gz | cmp - t.txt && echo HOST-GZ
bzcat host.bz2 | cmp - t.txt && echo HOST-BZ
zcat r.gz > r1; bzcat r.bz2 > r2; cmp r1 r2 && echo BYTE-VIEW
bunzip2 -s -c host.bz2 | cmp - t.txt && echo HOST-BZ-SMALL
bzip2 -k small.txt rep.txt && bunzip2 -c rep.txt.bz2 | cmp - rep.txt && echo BZ-FALLBACK
mkdir d; cp t.txt /bin/cat d
tar czf d.tgz d && tar cjf d.tbz d && rm -r d
tar xzf d.tgz && cmp d/t.txt t.txt && cmp d/cat /bin/cat && echo TAR-Z
rm -r d
tar xjf d.tbz && cmp d/t.txt t.txt && cmp d/cat /bin/cat && echo TAR-J
echo hello | gzip | gunzip
sha256sum t.txt
echo -n abc | sha256sum
shutdown 0
EOS
)
plain=$(printf '%s\n' "$got" | sed -E 's/^[^ ]*[$#] //')
for w in GZ-MADE BZ-MADE GZ-BINARY BZ-BINARY HOST-GZ HOST-BZ BYTE-VIEW HOST-BZ-SMALL BZ-FALLBACK TAR-Z TAR-J hello \
         "$want  t.txt" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  <stdin>"; do
    printf '%s\n' "$plain" | grep -qx -- "$w" || { echo "FAIL zip: missing '$w'"; fail=1; }
done
# what trinix made, read by the host's tools
out/tfs getb $D /tmp/t.txt.gz $W/trinix.gz && gzip -dc $W/trinix.gz | cmp -s - $W/t.txt ||
    { echo "FAIL zip: host gzip cannot read trinix's t.txt.gz"; fail=1; }
out/tfs getb $D /tmp/t.txt.bz2 $W/trinix.bz2 && bzip2 -dc $W/trinix.bz2 | cmp -s - $W/t.txt ||
    { echo "FAIL zip: host bzip2 cannot read trinix's t.txt.bz2"; fail=1; }
for f in small rep; do
    out/tfs getb $D /tmp/$f.txt.bz2 $W/trinix-$f.bz2 && bzip2 -c $W/$f.txt | cmp -s - $W/trinix-$f.bz2 ||
        { echo "FAIL zip: trinix's $f.txt.bz2 differs from the host's"; fail=1; }
done
[ $fail -eq 0 ] && echo "ok   zip (gzip, bzip2, tar z/j, sha256sum; .gz/.bz2 and sums agree with the host)"
[ $fail -eq 0 ] || printf '%s\n' "$got" | tail -30
exit $fail
