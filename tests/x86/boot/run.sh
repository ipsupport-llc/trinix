#!/bin/sh
# tests/x86/boot/run.sh - suite x86boot: trinix on x86-64 boots in
# QEMU from a fresh disk image to a shell, twice (docs/PORT-X86-64.md):
# modern-only virtio on q35 (Proxmox's shape) and the legacy
# interface of a transitional device on pc. The kernel and world come
# from `make buildkernel buildworld TARGET=x86_64`; QEMU is
# qemu-system-x86_64 from PATH, or one linux/amd64 Docker image
# (Colima on this host), else the suite only reports it did not run.
# The console session is drive.py's, over QEMU's telnet serial port.
cd "$(dirname "$0")/../../.."
O=out/test-x86boot
K=out/x86_64/kernel.elf
mkdir -p $O
[ -f $K ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86boot: no $K or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
PORT=$((20000 + $$ % 20000))
CTR=x86boot-$$
QEMU=
cleanup() {
    docker rm -f "$CTR" > /dev/null 2>&1
    if [ -n "$QPID" ]; then kill "$QPID" 2>/dev/null; fi
    rm -f $O/disk.img
}
trap cleanup EXIT INT TERM
if command -v qemu-system-x86_64 > /dev/null 2>&1; then
    QEMU=qemu-system-x86_64
elif command -v docker > /dev/null 2>&1; then
    if ! docker image inspect x86qemu:test > /dev/null 2>&1; then
        mkdir -p $O/qemuimg
        printf 'FROM alpine:latest\nRUN apk add --no-cache qemu-system-x86_64\n' > $O/qemuimg/Dockerfile
        docker build -q --platform linux/amd64 -t x86qemu:test $O/qemuimg > /dev/null 2>&1
    fi
    docker image inspect x86qemu:test > /dev/null 2>&1 && QEMU=docker
fi
if [ -z "$QEMU" ]; then
    echo "x86boot: not run (no qemu-system-x86_64 or docker)"
    exit 0
fi
MACHINE=x86_64 sh os/mkdisk.sh $O/disk.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86boot: mkdisk"; cat $O/mkdisk.log; exit 1; }
fail=0
for cfg in "q35 disable-legacy=on" "pc disable-modern=true"; do
    set -- $cfg
    PORT=$((PORT + 1))                  # each QEMU its own port: the last one's may still be held
    echo "x86boot: machine $1, virtio $2"
    CTR_USED=
    QPID=
    if [ "$QEMU" = docker ]; then
        docker rm -f "$CTR" > /dev/null 2>&1
        docker run -d --name "$CTR" --platform linux/amd64 -p 127.0.0.1:$PORT:4555 \
            -v "$PWD/out/x86_64:/k:ro" -v "$PWD/$O/disk.img:/disk.img" \
            x86qemu:test qemu-system-x86_64 -machine $1 -m 256 -kernel /k/kernel.elf \
            -drive file=/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,$2 \
            -serial telnet::4555,server -display none -no-reboot > /dev/null || { echo "FAIL x86boot: docker run"; exit 1; }
        CTR_USED=1
    else
        qemu-system-x86_64 -machine $1 -m 256 -kernel $K \
            -drive file=$O/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,$2 \
            -serial telnet:127.0.0.1:$PORT,server -display none -no-reboot > $O/qemu-$1.log 2>&1 &
        QPID=$!
    fi
    python3 -I tests/x86/boot/drive.py $PORT || fail=1
    if [ $fail -ne 0 ] && [ -n "$CTR_USED" ]; then docker logs "$CTR" > $O/qemu-$1.log 2>&1; fi
    if [ $fail -ne 0 ]; then echo "x86boot: qemu log ($1):"; cat $O/qemu-$1.log; fi
    docker rm -f "$CTR" > /dev/null 2>&1
    if [ -n "$QPID" ]; then kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null; QPID=; fi
    [ $fail -ne 0 ] && break
done
[ $fail -eq 0 ] && echo "x86boot: passed (q35 modern-only, pc legacy)"
exit $fail
