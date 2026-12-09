#!/bin/sh
# tests/self/run.sh - inside trinix, rebuild the toolchain, libc and
# the kernel from /usr/src with make (pdpmake and the generated
# /usr/src/Makefile) and require byte-identical results (the compiler
# reproduces itself), then use the fresh trc and boot the new kernel
# (kinstall puts it into kernel slot B).
cd "$(dirname "$0")/../.."
D=${SELF_IMG:-out/test-self.img}
R=${D%.img}                       # this run's own files (smpself runs beside self)
sh os/mkdisk.sh $D >/dev/null
out/tfs put $D tests/lib/autologin /etc/autologin
# reference output of the host trc for floating-point-heavy sources,
# wherever they are under os/lib; FP is their /usr/src paths (os/install.sh)
FP=
for f in math stdlib; do
    s=$(find os/lib/arch/trivm os/lib -maxdepth 1 -name $f.c | head -1)
    out/trc -I os/include -o $R-$f.tas $s && tail -n +2 $R-$f.tas > $R-$f.ref
    out/tfs put $D $R-$f.ref /tmp/$f.ref
    FP="$FP ${s#os/}"
done
# SELF_PART=tools: the toolchain, its floating-point output, a stage-2
# program and libc; SELF_PART=system: the kernel, installkernel and the
# reboot into it; unset, both. Each part builds with the installed
# compiler, so the two run side by side (selfhost and selfsys).
PART=${SELF_PART:-all}
case $PART in tools) drop='^S:' ;; system) drop='^T:' ;; all) drop='^X:' ;; *) echo "FAIL selfhost: SELF_PART is tools or system"; exit 2 ;; esac
got=$(sed -e "/$drop/d" -e 's/^[TS]://' -e "s|@J@|${MAKEJ:-}|g" -e "s|@FP@|$FP|g" <<'EOS' | timeout -s USR1 -k 10 900 out/trivm -d $D out/bios.trx 2>&1
cd /usr/src
T:make @J@ toolchain && echo MADE-toolchain
T:cmp /usr/obj/tas /bin/tas && echo SAME-tas
T:cmp /usr/obj/tld /bin/tld && echo SAME-tld
T:cmp /usr/obj/trc /bin/trc && echo SAME-trc
T:cmp /usr/obj/fsck /sbin/fsck && echo SAME-fsck
T:for p in @FP@; do f=$(basename $p .c); /usr/obj/trc -o /tmp/$f.tas /usr/src/$p && tail -n +2 /tmp/$f.tas > /tmp/$f.got && cmp /tmp/$f.got /tmp/$f.ref && echo SAME-fp-$f; done
cd /tmp
T:echo 'int main(void) { printf("stage2 %d\n", 6 * 7); return 0; }' > s2.c
T:/usr/obj/trc -o s2.tas s2.c && /usr/obj/tas -o s2.o s2.tas && /usr/obj/tld -o s2 /usr/lib/crt0.o s2.o /usr/lib/libc.a && ./s2
cd /usr/src
T:make @J@ libc && cmp /usr/obj/lib/libc.a /usr/lib/libc.a && echo SAME-libc
S:make @J@ kernel && echo KERNEL-LINKED
S:cmp /usr/obj/kernel/kernel /boot/kernel && echo SAME-kernel
S:make -n installkernel
S:make installkernel
S:echo Z9reboot > /home/before-reboot
S:reboot
S:cat /home/before-reboot
S:sysctl kernel.bootslot
shutdown 0
EOS
)
fail=0
TOOLS='MADE-toolchain SAME-tas SAME-tld SAME-trc SAME-fsck SAME-fp-math SAME-fp-stdlib SAME-libc'
SYSTEM='KERNEL-LINKED SAME-kernel'
case $PART in tools) want="$TOOLS" ;; system) want="$SYSTEM" ;; *) want="$TOOLS $SYSTEM" ;; esac
[ $PART != system ] && set -- "stage2 42" || set --
[ $PART != tools ] && set -- "$@" "kinstall: " "\[trivm: reboot\]" "kernel.bootslot = B"
for w in $want "$@"; do
    # whole lines only: the echoed command text must not count
    printf '%s\n' "$got" | sed -E 's/^[^ ]*[$#] //' | grep -qx -- "$w.*" || { echo "FAIL selfhost: missing $w"; fail=1; }
done
[ $PART != tools ] && { printf '%s\n' "$got" | grep -qx "Z9reboot" || { echo "FAIL selfhost: file written before reboot not read back"; fail=1; }; }
[ $fail -eq 0 ] && echo "ok   selfhost ($PART) (make inside trinix rebuilds the toolchain, libc and kernel byte-identically; the new kernel boots)"
[ $fail -eq 0 ] || { printf '%s\n' "$got" > ${SELF_IMG:-out/test-self.img}.console; printf '%s\n' "$got" | tail -20; }
exit $fail
