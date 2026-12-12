#!/bin/sh
# tests/rv64/gpio/run.sh - suite rv64gpio: jhgpio.c (/dev/gpio's JH7110
# SYS GPIO driver) against a model of its registers on the host. The
# board itself: docs/BOARDS.md "The 40-pin header".
cd "$(dirname "$0")/../../.."
O=out/test-rv64gpio
mkdir -p $O/inc/sys
cp os/include/sys/gpio.h $O/inc/sys/      # only it: the rest of os/include is trinix's libc
D=os/kernel/arch/riscv64
${CC:-cc} -std=c11 -Wall -Wextra -Werror -I $O/inc -I "$D" \
    tests/rv64/gpio/model.c "$D/jhgpio.c" -o "$O/model" || { echo "FAIL rv64gpio: build"; exit 1; }
timeout 10 "$O/model"
