#!/bin/sh
# tests/rv64/self/run.sh - suite rv64self: riscv64 trinix rebuilds itself
# from /usr/src with make (the same generated Makefile as trivm's, for
# this machine) and the results are byte-identical to what the host
# built: the toolchain, libc, the kernel and every program; then make
# install, and the installed compiler builds and runs a program; make
# installkernel puts the new kernel into slot B (kinstall) and the
# firmware boots it after a reboot. The suite selfhost does the same on
# trivm.
cd "$(dirname "$0")/../../.."
O=${SELF_OUT:-out/test-rv64self}
mkdir -p $O
D=${SELF_IMG:-out/test-rv64self.img}
K=out/riscv64/bios.elf
[ -f $K ] || { echo "FAIL rv64self: no $K (make buildworld TARGET=riscv64)"; exit 1; }
# room for the build: its directories have entries of 264 bytes
MACHINE=riscv64 sh os/mkdisk.sh $D 65536 > /dev/null || { echo "FAIL rv64self: mkdisk"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
# TRIVM_CPUS and MAKEJ: the smp suite runs this on four harts with -j4.
# SELF_PART=tools: the toolchain, libc, make install and a program built
# with the installed cc; SELF_PART=system: the kernel, the programs and
# installkernel with the reboot; unset, both in one boot. Each part
# builds with the installed compiler, so the two run side by side
# (tests/run-all.sh: rv64self and rv64selfsys, and their smp forms).
PART=${SELF_PART:-all}
case $PART in
tools) drop='^S:' ;;
system) drop='^T:' ;;
all) drop='^X:' ;;
*) echo "FAIL rv64self: SELF_PART is tools or system"; exit 2 ;;
esac
sed -e "/$drop/d" -e 's/^[TS]://' -e "s|@J@|${MAKEJ:-}|g" <<'EOS' | timeout -s USR1 -k 10 2700 out/trivm -m rv64 --no-host-calls -c ${TRIVM_CPUS:-1} -d $D $K > $O/console.raw 2>&1
cd /usr/src
T:make @J@ toolchain && echo MADE-toolchain
T:cmp /usr/obj/tas /bin/tas && echo SAME-tas
T:cmp /usr/obj/tld /bin/tld && echo SAME-tld
T:cmp /usr/obj/trc /bin/trc && echo SAME-trc
T:cmp /usr/obj/fsck /sbin/fsck && echo SAME-fsck
T:make @J@ libc && cmp /usr/obj/lib/libc.a /usr/lib/libc.a && echo SAME-libc
S:make @J@ kernel && cmp /usr/obj/kernel/kernel /boot/kernel.elf && echo SAME-kernel
S:make @J@ bin && echo MADE-bin
S:d=0; for f in /usr/obj/bin/* /usr/obj/sbin/*; do cmp -s $f /$(basename $(dirname $f))/$(basename $f) || { d=$((d+1)); echo DIFF $f; }; done; echo "PROGRAMS-DIFFER $d"
T:make install && echo INSTALLED
T:cd /tmp && echo 'int main(void) { printf("stage2 %d\n", 6 * 7); return 0; }' > s2.c && cc -o s2 s2.c && ./s2
S:cd /usr/src && make installkernel
S:reboot
S:sysctl kernel.bootslot
shutdown 0
EOS
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console.raw > $O/console.log
fail=0
TOOLS='MADE-toolchain SAME-tas SAME-tld SAME-trc SAME-fsck SAME-libc INSTALLED'
SYSTEM='SAME-kernel MADE-bin'
case $PART in tools) want="$TOOLS" ;; system) want="$SYSTEM" ;; *) want="$TOOLS $SYSTEM" ;; esac
extra=0; [ $PART != system ] && { grep -qx "stage2 42.*" $O/console.log || { echo "FAIL rv64self: missing stage2 42"; extra=1; }; }
[ $PART != tools ] && for w in "PROGRAMS-DIFFER 0" "kinstall: .* words in slot B" "kernel.bootslot = B"; do
    grep -qx -- "$w.*" $O/console.log || { echo "FAIL rv64self: missing $w"; extra=1; }
done
for w in $want; do
    grep -qx -- "$w.*" $O/console.log || { echo "FAIL rv64self: missing $w"; fail=1; }
done
[ $extra -eq 0 ] || fail=1
[ $fail -eq 0 ] && echo "ok   rv64self ($PART) (make inside riscv64 trinix rebuilds the toolchain, libc, kernel and programs byte-identically; install works; the new kernel boots from slot B)"
[ $fail -eq 0 ] || tail -20 $O/console.log
exit $fail
