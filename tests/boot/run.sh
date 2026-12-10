#!/bin/sh
# tests/boot/run.sh - the firmware (docs/OS.md "Boot"): kernel slots A
# and B, kinstall into the other slot and a trial boot that init
# confirms, a damaged slot found by its checksum, the tries counter
# after a kernel that never comes up, the boot menu, /proc/bootinfo, and
# the in-place upgrade of a disk with the first boot-block format.
cd "$(dirname "$0")/../.."
D=out/test-boot.img
U=out/test-boot-old.img
O=out/test-boot
rm -rf $O
mkdir -p $O
fail=0
bad() { echo "FAIL boot: $1"; fail=1; }
has() { grep -aq -- "$2" "$1" || bad "$3 (no /$2/ in $1)"; }
sh os/mkdisk.sh $D > /dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tas -o $O/halt.o tests/boot/halt.tas && out/tld -r -b 2187 -e _start -o $O/halt.trx $O/halt.o || exit 1

# 1. a new disk boots slot A; kinstall writes slot B, which boots next on
#    trial and becomes good once init sees the system up
timeout -k 10 300 out/trivm -q -d $D out/bios.trx > $O/1.log 2>&1 <<'EOS'
sysctl kernel.bootslot
kinstall /boot/kernel /boot/kernel.map
echo U1 $(cat /proc/uptime)
reboot
dmesg | head -1 | sed 's/^/D2 /'
sysctl kernel.bootslot
cat /proc/bootinfo
dmesg | grep 'good start'
ls /boot
shutdown 0
EOS
has $O/1.log "kernel.bootslot = A" "the first boot is not from slot A"
has $O/1.log "words in slot B, entry" "kinstall did not write slot B"
has $O/1.log "slot B: new kernel, try 1 of 3" "the BIOS did not try slot B"
has $O/1.log "kernel.bootslot = B" "the boot after kinstall is not from slot B"
has $O/1.log "tries *: 1 of 3" "/proc/bootinfo shows no try"
has $O/1.log "harts *: 1" "/proc/bootinfo shows no harts"
has $O/1.log "slot B reached a good start" "slot B was not confirmed"
has $O/1.log "kernel.B.map" "kinstall did not copy the map for slot B"
# the clock starts again at a reboot: the new kernel's first log line
# is stamped near 0, below the uptime the old one had (with the clock
# carried over it would be at least that); no timing involved
u1=$(grep -a '^U1 ' $O/1.log | awk '{print int($2 * 1000)}')
d2=$(grep -a '^D2 ' $O/1.log | sed 's/^D2 \[ *\([0-9.]*\)\].*/\1/' | awk '{print int($1 * 1000)}')
[ -n "$u1" ] && [ -n "$d2" ] && [ "$d2" -lt "$u1" ] || bad "the first log line after a reboot ($d2 ms) is not below the uptime before it ($u1 ms)"
out/tfs boot $D > $O/1.boot
has $O/1.boot "active B, tries 0" "slot B is not the active slot after a good start"
has $O/1.boot "slot B: .*good.*checksum ok" "slot B is not good"

# 2. the boot menu (bootwait=60: wait for Esc even though the console is
#    a pipe): slot A for this boot only, single user, new arguments
timeout 300 python3 -I tests/lib/drive.py -- out/trivm -q -B bootwait=60 -d $D out/bios.trx > $O/2.log 2>&1 <<'EOS'
?Esc: boot menu
^[
?Enter  boot the active slot
a
?<- this boot
s
?single user: on
e
?\^U clears
^U
single hello=1
?boot arguments: "single hello=1"

?single-user mode
sysctl kernel.bootslot kernel.bootargs
grep picked /proc/bootinfo
shutdown 0
EOS
has $O/2.log "kernel.bootslot = A" "the menu's slot A did not boot"
has $O/2.log "kernel.bootargs = single hello=1" "the arguments from the menu did not reach the kernel"
has $O/2.log "picked *: in the boot menu" "/proc/bootinfo: not picked in the menu"
out/tfs boot $D | grep -q "^active B" || bad "the menu's choice changed the active slot"

# 3. slot B damaged: the BIOS sees its checksum fail and boots slot A
startB=$(out/tfs boot $D | sed -n 's/^slot B: blocks \([0-9]*\)-.*/\1/p')
python3 -I tests/boot/flip.py $D $((startB + 7)) 100
out/tfs boot $D | grep -q "^slot B: .*checksum BAD" || bad "flip.py did not damage slot B"
timeout -k 10 300 out/trivm -q -d $D out/bios.trx > $O/3.log 2>&1 <<'EOS'
sysctl kernel.bootslot
dmesg | grep failed
shutdown 0
EOS
has $O/3.log "slot B: checksum mismatch" "the BIOS did not find the damage"
has $O/3.log "kernel.bootslot = A" "not back on slot A after the damage"
has $O/3.log "slot B failed (its checksum failed); running slot A" "no fallback message in the kernel log"
out/tfs boot $D > $O/3.boot
has $O/3.boot "active A" "slot A is not active after the damage"
has $O/3.boot "slot B: .*bad" "slot B is not marked bad"

# 4. a kernel that never comes up (it halts at once): three tries, then
#    the BIOS goes back to slot A and says so
out/tfs kernel $D $O/halt.trx > $O/4.inst
has $O/4.inst "kernel in slot B" "tfs kernel did not use slot B"
for n in 1 2 3; do
    timeout -k 10 60 out/trivm -q -d $D out/bios.trx < /dev/null > $O/4-$n.log 2>&1
    rc=$?
    [ $rc -eq 42 ] || bad "try $n: the broken kernel did not run (exit $rc)"
    has $O/4-$n.log "slot B: new kernel, try $n of 3" "try $n was not counted"
done
timeout -k 10 300 out/trivm -q -d $D out/bios.trx > $O/4.log 2>&1 <<'EOS'
grep fallback /proc/bootinfo
dmesg | grep failed
shutdown 0
EOS
has $O/4.log "slot B: 3 boots without a good start; back to slot A" "the BIOS did not fall back after the tries"
has $O/4.log "slot B failed (it never reached a good start); running slot A" "no tries message in the kernel log"
has $O/4.log "fallback *: from slot B: it never reached a good start" "/proc/bootinfo: no fallback"
out/tfs fsck $D > $O/4.fsck || bad "fsck after the boots"

# 5. a disk of the first format (one kernel; here the broken one) with
#    files on it is upgraded in place, then gets the system and boots.
#    26244 blocks: the system and the default packages take some 18800,
#    and TriLM (20750, when `make trilm` made it) does not fit, as in CI
out/tfs mkfs $U 26244 2187 $O/halt.trx old > /dev/null || bad "mkfs old"
out/tfs putb $U out/kernel.trx /big
out/tfs put $U os/etc/profile /profile
out/tfs mkdir $U /boot
out/tfs put $U out/os/kernel.map /boot/kernel.map
s1=$(out/tfs cat $U /profile | cksum)
s2=$(cksum < out/kernel.trx)
out/tfs boot $U | grep -q "^format 0" || bad "mkfs old did not make the first format"
out/tfs upgrade $U > $O/5.up || bad "tfs upgrade"
has $O/5.up "data blocks moved" "tfs upgrade said nothing"
out/tfs fsck $U > $O/5.fsck || { bad "fsck after the upgrade"; cat $O/5.fsck; }
[ "$(out/tfs cat $U /profile | cksum)" = "$s1" ] || bad "a file changed in the upgrade"
out/tfs getb $U /big $O/big
[ "$(cksum < $O/big)" = "$s2" ] || bad "a big file changed in the upgrade"
out/tfs boot $U > $O/5.boot
has $O/5.boot "slot A: blocks 1-486, good" "the old kernel is not slot A"
out/tfs ls $U /boot | grep -q " kernel.A.map$" || bad "the upgrade did not keep the old kernel's map as kernel.A.map"
sh os/install.sh $U > /dev/null || bad "install.sh after the upgrade"
out/tfs put $U tests/lib/autologin /etc/autologin
timeout -k 10 300 out/trivm -q -d $U out/bios.trx > $O/5.log 2>&1 <<'EOS'
sysctl kernel.bootslot
shutdown 0
EOS
has $O/5.log "kernel.bootslot = B" "the upgraded disk did not boot its new kernel"

rm -f $U
[ $fail -eq 0 ] && rm -rf $O $D
[ $fail -eq 0 ] && echo "ok   boot (slots A/B, kinstall and a confirmed trial boot, checksum and tries fallback, boot menu, /proc/bootinfo, upgrade of an old disk)"
exit $fail
