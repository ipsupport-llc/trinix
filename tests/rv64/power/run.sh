#!/bin/sh
# Compile the production reset and heartbeat logic against host MMIO and SBI models.
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-rv64power
D=os/kernel/arch/riscv64
mkdir -p "$O"
${CC:-cc} -std=c11 -Wall -Wextra -Werror -ffreestanding -D__riscv -I "$D" \
    tests/rv64/power/model.c "$D/power.c" -o "$O/model"
timeout 10 "$O/model"
