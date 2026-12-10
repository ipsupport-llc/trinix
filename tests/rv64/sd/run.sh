#!/bin/sh
# Exercise the kernel's SD protocol against a host model of the MSHC registers.
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-rv64sd
D=os/kernel/arch/riscv64
mkdir -p "$O"
${CC:-cc} -std=c11 -Wall -Wextra -Werror -I "$D" \
    tests/rv64/sd/model.c "$D/dwmmc.c" -o "$O/model"
timeout 10 "$O/model"

QEMU=${QEMU_RISCV64:-qemu-system-riscv64}
if ! command -v "$QEMU" >/dev/null; then
    echo "skip rv64sd guest (no qemu-system-riscv64)"
    exit 0
fi
${MAKE:-make} -s -f Makefile -f tests/rv64/sd/guest.mk TARGET=riscv64 "$O/Image" "$O/guest.elf"
MACHINE=riscv64 sh os/mkdisk.sh "$O/root.img"
out/tfs put "$O/root.img" "$O/guest.elf" /root/sdwait
for harts in 1 4; do
    log=$O/guest-$harts.log
    if ! python3 -I tests/lib/drive.py -t 60 -- "$QEMU" -M virt -m 512M -smp "$harts" \
        -display none -monitor none -serial stdio -no-reboot \
        -kernel "$O/Image" -initrd "$O/root.img" -append 'single vmcheck sdirq=1' >"$log" 2>&1 <<'EOS'
?Type 'help'
/root/sdwait && echo "SD GUEST ""PASS"
?^SD guest: write pending$
go
?^PEER ran during SD write$
?^SD guest: write resumed$
?^SD GUEST PASS$
shutdown 0
?trinix: shutdown
EOS
    then
        cat "$log"
        exit 1
    fi
    echo "ok   rv64sd guest: a second process used the console during a pending write ($harts harts)"
done
