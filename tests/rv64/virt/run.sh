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
printf 'file from before grow\n' >"$O/proof"
out/tfs put "$O/root.img" "$O/proof" /root/grow-proof
# Extend the device without changing its TFS metadata.
python3 -c 'import sys; f = open(sys.argv[1], "r+b"); f.truncate(53248 * 4096)' "$O/root.img"

boot()
{
    cpu=$1 timer=$2 log=$O/$1.log
    if python3 -I tests/lib/drive.py -t 90 -- "$QEMU" -M virt -m 512M -smp 4 \
        -display none -monitor none -serial stdio -no-reboot -bios "$BIOS" \
        -cpu "rv64,sstc=$cpu" -kernel "$V/Image" -initrd "$O/root.img" \
        -append 'single vmcheck' >"$log" 2>&1 <<EOS
?Type 'help'
sysctl -n kernel.wallclock
?^0$
service ntpdate enabled && echo "NTP""-AUTO"
?^NTP-AUTO$
date '+NO-RTC-%F'
?^NO-RTC-1970-01-01$
dmesg | grep 'root fs: grew'
?root fs: grew from 49152 to 53248 blocks \([1-9][0-9]* data blocks moved\)
cat /root/grow-proof
?^file from before grow$
mount -o remount,ro / && fsck -n -f
?/[0-9]+ data blocks in use; clean$
mount -o remount,rw /
uname -m
?^riscv64$
ls /
?^usr$
nproc
?^4$
dmesg | grep -c 'smp: hart online'
?^3$
dmesg | grep -E 'heartbeat:|watchdog:'
?heartbeat: no LED found$
?watchdog: no usable watchdog found$
dmesg | grep 'seeded from FDT rng-seed'
?random: ChaCha20, seeded from FDT rng-seed$
spin busy0 9 >/dev/null & spin busy1 9 >/dev/null & spin busy2 9 >/dev/null & spin busy3 9 >/dev/null & wait
cat /proc/cpuinfo
?^processor *: 0$
?^model name *: riscv$
?^isa *: rv64
?^hart MIPS *: [1-9][0-9]*\.[0-9][0-9] \(measured while busy\)$
?^processor *: 1$
?^model name *: riscv$
?^isa *: rv64
?^hart MIPS *: [1-9][0-9]*\.[0-9][0-9] \(measured while busy\)$
?^processor *: 2$
?^model name *: riscv$
?^isa *: rv64
?^hart MIPS *: [1-9][0-9]*\.[0-9][0-9] \(measured while busy\)$
?^processor *: 3$
?^model name *: riscv$
?^isa *: rv64
?^timer *: $timer$
?^hart MIPS *: [1-9][0-9]*\.[0-9][0-9] \(measured while busy\)$
?^console *: 8250 via PLIC$
?^cpu MIPS *: [1-9][0-9]*\.[0-9][0-9] \(measured while busy\)$
?^instructions *: [1-9][0-9]*k$
?^cycles *: [1-9][0-9]*k$
insmod gmac; echo "gmac-status \$?"
?No such device
?^gmac-status 1$
echo ramdisk-write > /tmp/rv64virt
cat /tmp/rv64virt
?^ramdisk-write$
printf '%s\\n' '#include <stdio.h>' 'int main(void) { puts("hello from cc"); return 0; }' >/tmp/hello.c
cd /tmp
cc -o hello hello.c && ./hello
?^hello from cc$
thrtest shrink; echo "shrink-status \$?"
?^shrink-status 139$
sysctl -n kernel.heartbeat
?^1$
sysctl kernel.heartbeat=0
?^kernel.heartbeat = 0$
sysctl kernel.heartbeat=2 && echo unexpected || echo rejected
?^rejected$
sysctl -n kernel.heartbeat
?^0$
sysctl kernel.heartbeat=1
?^kernel.heartbeat = 1$
shutdown 0
?trinix: shutdown
EOS
    then
        if grep -q 'sysctl: kernel.heartbeat =' "$log"; then
            echo "FAIL rv64virt: a successful sysctl printed an error prefix (see $log)"
            return 1
        fi
        echo "rv64virt: $timer, 4 harts, no-RTC clock defaults, FDT CPU and entropy, busy MIPS, UART, RAM disk grow and fsck, no JH7110 NIC, LED/watchdog log, sysctl, cc, TLB shootdown, shutdown passed"
    else
        cat "$log"
        echo "FAIL rv64virt: $timer (see $log)"
        return 1
    fi
}

boot true Sstc
boot false 'SBI TIME'

# QEMU exits on a firmware reset with -no-reboot. A printed message
# alone is insufficient: drive.py waits for the emulator to exit.
if python3 -I tests/lib/drive.py -t 90 -- "$QEMU" -M virt -m 512M -smp 4 \
    -display none -monitor none -serial stdio -no-reboot -bios "$BIOS" \
    -kernel "$V/Image" -initrd "$O/root.img" -append 'single vmcheck' >"$O/reboot.log" 2>&1 <<'EOS'
?Type 'help'
reboot
?trinix: reboot
EOS
then
    echo "rv64virt: 4-hart SRST reboot passed"
else
    cat "$O/reboot.log"
    echo "FAIL rv64virt: reboot"
    exit 1
fi

python3 -I tests/ttyedit/run.py --qemu "$QEMU" "$BIOS" "$V/Image" "$O/root.img"
