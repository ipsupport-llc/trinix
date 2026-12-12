#!/bin/sh
# tests/baseab/run.sh - suite baseab: the base in two trees, A and B,
# paired with the kernel slots (docs/OS.md "The base: trees A and B").
# A new disk runs tree A; install.sh --update writes tree B and the
# kernel into slot B, and the next boot runs both, confirmed; a second
# update (tree A, with a kernel that never comes up) falls back after
# its tries, and the old base comes back with the old kernel.
cd "$(dirname "$0")/../.."
export TRINIX_NO_TRILM=1     # two trees fill the test disk; TriLM (outside them) has no part here
D=out/test-baseab.img
O=out/test-baseab
rm -rf $O
mkdir -p $O
fail=0
bad() { echo "FAIL baseab: $1"; fail=1; }
has() { grep -aq -- "$2" "$1" || bad "$3 (no /$2/ in $1)"; }
boot() { timeout ${2:-300} out/trivm -q -d $D out/bios.trx > $O/$1.log 2>&1; rc=$?; }
mark() { echo "$2" > $O/mark; TFS_TREE=$1 out/tfs put $D $O/mark /usr/share/base-id; }
sh os/mkdisk.sh $D > /dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tas -o $O/halt.o tests/boot/halt.tas && out/tld -r -b 2187 -e _start -o $O/halt.trx $O/halt.o || exit 1
mark A one

# 1. a new disk: slot A, tree A
boot 1 <<'EOS'
sysctl kernel.bootslot kernel.basetree
cat /usr/share/base-id
ls -l /bin
shutdown 0
EOS
has $O/1.log "kernel.basetree = A" "a new disk does not run tree A"
has $O/1.log "^one" "tree A's file not under /usr"
has $O/1.log "bin -> /usr/bin" "/bin is not a link into /usr"

# 2. an update: tree B and slot B, switched together, confirmed
sh os/install.sh --update $D > $O/2.inst || bad "install.sh --update"
has $O/2.inst "updating base tree B" "the update did not pick tree B"
mark B two
out/tfs boot $D > $O/2.boot
has $O/2.boot "active B" "the update did not make slot B active"
has $O/2.boot "slot B: .*tree B" "slot B is not bound to tree B"
boot 2 <<'EOS'
sysctl kernel.bootslot kernel.basetree
cat /usr/share/base-id
ls /system/A/share/base-id /system/B/share/base-id
dmesg | grep 'good start'
shutdown 0
EOS
has $O/2.log "kernel.bootslot = B" "the update's kernel did not boot"
has $O/2.log "kernel.basetree = B" "the update's kernel does not run tree B"
has $O/2.log "^two" "tree B's file not under /usr"
has $O/2.log "slot B reached a good start" "the update was not confirmed"

# 3. a bad update (tree A, a kernel that never comes up): three tries,
#    then the old kernel and the old base, tree B
sh os/install.sh --update $D > $O/3.inst || bad "the second update"
has $O/3.inst "updating base tree A" "the second update did not pick tree A"
mark A three
TFS_TREE=A out/tfs kernel $D $O/halt.trx > $O/3.kern
out/tfs boot $D > $O/3.boot
has $O/3.boot "slot A: .*trial.*tree A" "slot A does not hold the trial on tree A"
for n in 1 2 3; do
    boot 3-$n 60 < /dev/null
    [ $rc -eq 42 ] || bad "try $n: the broken kernel did not run (exit $rc)"
done
boot 3 <<'EOS'
sysctl kernel.bootslot kernel.basetree
cat /usr/share/base-id
shutdown 0
EOS
has $O/3.log "slot A: 3 boots without a good start; back to slot B" "no fallback after the tries"
has $O/3.log "kernel.basetree = B" "the fallback did not bring tree B back"
has $O/3.log "^two" "the old base's file is not back"
out/tfs fsck $D > $O/fsck || bad "fsck after the updates"

[ $fail -eq 0 ] && echo "ok   baseab (the base in trees A/B with the kernel slots: an update switches both, a failed one falls back to both)"
[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
