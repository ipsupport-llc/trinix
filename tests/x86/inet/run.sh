#!/bin/sh
# tests/x86/inet/run.sh - suite x86inet: IPv4 in trinix on x86-64
# through the virtio-net driver (os/modules/arch/x86_64/tnic.c) and
# QEMU's user networking. The guest runs tests/x86/inet/profile on
# autologin and powers off; this script checks the console log. No
# console input: a nested-emulated guest drops burst input on the
# UART FIFO, so the checks ride on the boot, not on typing.
cd "$(dirname "$0")/../../.."
O=out/test-x86inet
K=out/x86_64/kernel.elf
mkdir -p $O
[ -f $K ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86inet: no $K or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
cleanup() { rm -f $O/disk.img; if [ -n "$HTTPD" ]; then kill "$HTTPD" 2>/dev/null; fi; }
trap cleanup EXIT INT TERM
QEMU=
if command -v qemu-system-x86_64 > /dev/null 2>&1; then
    QEMU=native
elif command -v docker > /dev/null 2>&1; then
    if ! docker image inspect x86qemu:test > /dev/null 2>&1; then
        mkdir -p $O/qemuimg
        printf 'FROM alpine:latest\nRUN apk add --no-cache qemu-system-x86_64\n' > $O/qemuimg/Dockerfile
        docker build -q --platform linux/amd64 -t x86qemu:test $O/qemuimg > /dev/null 2>&1
    fi
    docker image inspect x86qemu:test > /dev/null 2>&1 && QEMU=docker
fi
if [ -z "$QEMU" ]; then
    echo "x86inet: not run (no qemu-system-x86_64 or docker)"
    exit 0
fi
rm -rf $O/disk.img
MACHINE=x86_64 sh os/mkdisk.sh $O/disk.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86inet: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $O/disk.img tests/lib/autologin /etc/autologin
printf 'console   /sbin/login      xterm   on\n' > $O/ttys
out/tfs put $O/disk.img $O/ttys /etc/ttys   # the autologin profile runs once: no ttyv logins here
out/tfs put $O/disk.img tests/x86/inet/profile /root/.profile
# The host HTTP server the guest reaches as http://10.0.2.2:18081: a
# one-shot nc loop in the container, or python's http.server module
# shape through a file the native run serves from the work dir.
mkdir -p $O/www
printf 'hello-from-container-host\n' > $O/www/hi.txt
if [ "$QEMU" = docker ]; then
    timeout 900 docker run --rm --platform linux/amd64 \
        -v "$PWD/out/x86_64:/k:ro" -v "$PWD/$O/disk.img:/disk.img" -v "$PWD/$O/www:/www:ro" \
        x86qemu:test sh -c "while true; do { printf 'HTTP/1.0 200 OK\r\nContent-Length: 26\r\nConnection: close\r\n\r\n'; cat /www/hi.txt; } | nc -l -p 18081 >/dev/null 2>&1; done &
        exec qemu-system-x86_64 -machine q35 -m 256 -kernel /k/kernel.elf -drive file=/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,disable-legacy=on -netdev user,id=n0 -device virtio-net-pci,netdev=n0,disable-legacy=on -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none" \
        < /dev/null > $O/console.log 2>&1
else
    (cd $O/www && exec python3 -m http.server 18081) > /dev/null 2>&1 &
    HTTPD=$!
    timeout 900 qemu-system-x86_64 -machine q35 -m 256 -kernel $K \
        -drive file=$O/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,disable-legacy=on \
        -netdev user,id=n0 -device virtio-net-pci,netdev=n0,disable-legacy=on \
        -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none \
        < /dev/null > $O/console.log 2>&1
fi
tr -d '\r' < $O/console.log | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console.txt
fail=0
check() {   # check LABEL TEXT
    if grep -qF -- "$2" $O/console.txt; then echo "ok   $1"
    else echo "FAIL $1: missing '$2' (log $O/console.txt)"; fail=1; fi
}
check "eth0 configured by rc.net" "inet 10.0.2.15"
check "ping on loopback" "icmp_seq=2"
check "ping to the gateway" "2 received, 0% packet loss"
check "TCP over loopback connects and sends" "nc-done"
check "TCP over loopback compares equal" "same-lo"
check "HTTP from the host" "hello-from-container-host"
check "the session completes" "INET-DONE"
[ $fail -eq 0 ] && echo "x86inet: passed" || { echo "--- console (tail)"; tail -30 $O/console.txt; }
exit $fail
