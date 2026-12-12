#!/bin/sh
# Run the socket client beside QEMU so Unix sockets work with Docker too.
set -eu
# macOS compresses guest RAM independently of QEMU. Use Linux for
# the balloon RSS measurement when a Docker daemon is available.
linux=
if [ "$1" = balloon ] && [ "$(uname -s)" = Darwin ] && docker info >/dev/null 2>&1; then linux=yes; fi
if [ -z "$linux" ] && command -v qemu-system-x86_64 >/dev/null; then
    exec python3 -I "tests/x86/$1/drive.py"
elif command -v docker >/dev/null && docker info >/dev/null 2>&1; then
    # Run QEMU natively on the Docker host. Under qemu-user the
    # discard advisory may never reach the Linux memory manager.
    if ! docker image inspect x86qemu:python-native >/dev/null 2>&1; then
        printf 'FROM alpine:latest\nRUN apk add --no-cache qemu-system-x86_64 python3\n' |
            timeout 300 docker build -q -t x86qemu:python-native -
    fi
    trap 'docker rm -f "x86-$1-$$" >/dev/null 2>&1 || :' EXIT
    timeout 960 docker run --rm --name "x86-$1-$$" \
        -v "$PWD:/src:ro" -v "$PWD/out/test-x86$1:/src/out/test-x86$1" -w /src \
        x86qemu:python-native python3 -I "tests/x86/$1/drive.py"
else
    echo "x86$1: not run (no qemu-system-x86_64 or docker)"
fi
