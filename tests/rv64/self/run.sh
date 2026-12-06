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
# TRIVM_CPUS and MAKEJ: the smp suite runs this on four harts with -j4
sed -e "s|@J@|${MAKEJ:-}|g" <<'EOS' | timeout -s USR1 -k 10 2700 out/trivm -m rv64 --no-host-calls -c ${TRIVM_CPUS:-1} -d $D $K > $O/console.raw 2>&1
cd /usr/src
make @J@ toolchain && echo MADE-toolchain
cmp /usr/obj/tas /bin/tas && echo SAME-tas
cmp /usr/obj/tld /bin/tld && echo SAME-tld
cmp /usr/obj/trc /bin/trc && echo SAME-trc
cmp /usr/obj/fsck /sbin/fsck && echo SAME-fsck
make @J@ libc && cmp /usr/obj/lib/libc.a /usr/lib/libc.a && echo SAME-libc
make @J@ kernel && cmp /usr/obj/kernel/kernel /boot/kernel.elf && echo SAME-kernel
make @J@ bin && echo MADE-bin
d=0; for f in /usr/obj/bin/* /usr/obj/sbin/*; do cmp -s $f /$(basename $(dirname $f))/$(basename $f) || { d=$((d+1)); echo DIFF $f; }; done; echo "PROGRAMS-DIFFER $d"
make install && echo INSTALLED
cd /tmp && echo 'int main(void) { printf("stage2 %d\n", 6 * 7); return 0; }' > s2.c && cc -o s2 s2.c && ./s2
cd /usr/src && make installkernel
reboot
sysctl kernel.bootslot
shutdown 0
EOS
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console.raw > $O/console.log
fail=0
for w in MADE-toolchain SAME-tas SAME-tld SAME-trc SAME-fsck SAME-libc SAME-kernel MADE-bin "PROGRAMS-DIFFER 0" INSTALLED \
         "stage2 42" "kinstall: .* words in slot B" "kernel.bootslot = B"; do
    grep -qx -- "$w.*" $O/console.log || { echo "FAIL rv64self: missing $w"; fail=1; }
done
[ $fail -eq 0 ] && echo "ok   rv64self (make inside riscv64 trinix rebuilds the toolchain, libc, kernel and programs byte-identically; install works; the new kernel boots from slot B)"
[ $fail -eq 0 ] || tail -20 $O/console.log
exit $fail
