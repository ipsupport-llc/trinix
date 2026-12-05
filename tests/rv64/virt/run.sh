#!/bin/sh
# Boot a standard RISC-V Image under OpenSBI, with each timer path.
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-rv64virt
V=out/riscv64/virt
QEMU=${QEMU_RISCV64:-qemu-system-riscv64}
BIOS=${OPENSBI_RISCV64:-}
if [ -z "$BIOS" ]; then
    for f in /usr/lib/riscv64-linux-gnu/opensbi/generic/fw_dynamic.bin \
        /usr/share/opensbi/generic/fw_dynamic.bin \
        /usr/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin \
        /opt/homebrew/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin; do
        if [ -r "$f" ]; then BIOS=$f; break; fi
    done
fi
if ! command -v "$QEMU" >/dev/null || [ ! -r "$BIOS" ]; then
    if [ "${RV64VIRT_REQUIRED:-0}" = 1 ]; then
        echo "FAIL rv64virt: need qemu-system-riscv64 and OpenSBI fw_dynamic.bin"
        exit 1
    fi
    echo "skip rv64virt (no qemu-system-riscv64 or OpenSBI)"
    exit 0
fi

mkdir -p "$O"
${MAKE:-make} -s TARGET=riscv64 "$V/Image"
MACHINE=riscv64 sh os/mkdisk.sh "$O/root.img"
out/tfs put "$O/root.img" "$V/kernel.map" /boot/kernel.map

boot()
{
    cpu=$1 timer=$2 log=$O/$1.log
    if python3 -I tests/lib/drive.py -t 90 -- "$QEMU" -M virt -m 512M -smp 4 \
        -display none -monitor none -serial stdio -no-reboot -bios "$BIOS" \
        -cpu "rv64,sstc=$cpu" -kernel "$V/Image" -initrd "$O/root.img" \
        -append 'single vmcheck' >"$log" 2>&1 <<EOS
?Type 'help'
uname -m
?^riscv64$
ls /
?^usr$
nproc
?^4$
dmesg | grep -c 'smp: hart online'
?^3$
cat /proc/cpuinfo
?^timer *: $timer$
?^console *: 8250 via PLIC$
echo ramdisk-write > /tmp/rv64virt
cat /tmp/rv64virt
?^ramdisk-write$
printf '%s\\n' '#include <stdio.h>' 'int main(void) { puts("hello from cc"); return 0; }' >/tmp/hello.c
cd /tmp
cc -o hello hello.c && ./hello
?^hello from cc$
thrtest shrink; echo "shrink-status \$?"
?^shrink-status 139$
shutdown 0
?trinix: shutdown
EOS
    then
        echo "rv64virt: $timer, 4 harts, UART and RAM disk, cc, TLB shootdown, shutdown passed"
    else
        cat "$log"
        echo "FAIL rv64virt: $timer (see $log)"
        return 1
    fi
}

boot true Sstc
boot false 'SBI TIME'
