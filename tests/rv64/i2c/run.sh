#!/bin/sh
# tests/rv64/i2c/run.sh - suite rv64i2c: dwi2c.c (the DesignWare I2C
# master behind /dev/i2c0 and /dev/i2c5) against a model of it and two
# devices, on the host. The board: docs/BOARDS.md "The 40-pin header".
cd "$(dirname "$0")/../../.."
O=out/test-rv64i2c
mkdir -p $O
D=os/kernel/arch/riscv64
${CC:-cc} -std=c11 -Wall -Wextra -Werror -I "$D" \
    tests/rv64/i2c/model.c "$D/dwi2c.c" -o "$O/model" || { echo "FAIL rv64i2c: build"; exit 1; }
timeout 10 "$O/model"
