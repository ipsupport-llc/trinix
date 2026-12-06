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
