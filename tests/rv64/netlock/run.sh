#!/bin/sh
# Two devices, one on each of QEMU virt's first two virtio-mmio buses.
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-rv64netlock
mkdir -p "$O"
${CC:-cc} -std=c11 -ffreestanding -D__trinix_archcheck__ -I os/include \
    tests/rv64/netlock/wake.c -o "$O/wake"
"$O/wake"
echo "ok   deferred wake between probe and sleep, coalescing, detach and retry after EAGAIN"
QEMU=${QEMU_RISCV64:-qemu-system-riscv64}
command -v "$QEMU" >/dev/null || { echo "skip rv64netlock (no QEMU)"; exit 0; }
V=out/riscv64
D=$O/root.img
trap 'rm -f "$D" "$D.new"' EXIT
for src in nic client; do
    out/trc --target=riscv64 -I os/include -I os/kernel -o "$O/$src.tas" tests/rv64/netlock/$src.c
    out/tas --target=riscv64 -o "$O/$src.o" "$O/$src.tas"
done
out/tld --target=riscv64 -b 65536 -o "$O/client" "$V/lib/crt0.o" "$O/client.o" "$V/lib/libc.a"
MACHINE=riscv64 sh os/mkdisk.sh "$D" >/dev/null
out/tfs put "$D" "$V/virt/kernel.map" /boot/kernel.map
out/tfs put "$D" "$O/nic.o" /lib/modules/tnic.o
out/tfs put "$D" "$O/client" /bin/client
out/tfs put "$D" tests/lib/autologin /etc/autologin
cat >"$O/rc.conf" <<'CONF'
ifconfig_eth0="10.0.2.15 netmask 255.255.255.0"
ifconfig_eth1="10.0.3.15 netmask 255.255.255.0"
ntpdate_enable="NO"
CONF
out/tfs put "$D" "$O/rc.conf" /etc/rc.conf
driver=run
if [ "${NETLOCK_BENCH:-0}" = 1 ]; then
    driver=bench
    out/trc --target=riscv64 -I os/include -o "$O/load.tas" tests/httpd/load.c
    out/tas --target=riscv64 -o "$O/load.o" "$O/load.tas"
    out/tld --target=riscv64 -b 65536 -o "$O/load" "$V/lib/crt0.o" "$O/load.o" "$V/lib/libc.a"
    out/tfs put "$D" "$O/load" /bin/load
    out/tfs put "$D" tests/httpd/scale.sh /etc/scale.sh
    out/tfs put "$D" "$V/ports/iperf3/iperf3.elf" /bin/iperf3
fi
python3 -I tests/rv64/netlock/$driver.py "$QEMU" -M virt -m 768M -smp 4 -display none \
    -monitor none -serial stdio -no-reboot -bios "${OPENSBI_RISCV64:-default}" \
    -kernel "$V/virt/Image" -initrd "$D" -global virtio-mmio.force-legacy=false \
    -netdev user,id=a -device virtio-net-device,bus=virtio-mmio-bus.0,netdev=a \
    -netdev user,id=b,net=10.0.3.0/24 -device virtio-net-device,bus=virtio-mmio-bus.1,netdev=b
