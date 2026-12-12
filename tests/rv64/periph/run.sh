#!/bin/sh
# tests/rv64/periph/run.sh - suite rv64periph: ptcpwm.c (/dev/pwm) and
# pl022.c (/dev/spi0) against models of their registers, on the host.
cd "$(dirname "$0")/../../.."
O=out/test-rv64periph
mkdir -p $O
D=os/kernel/arch/riscv64
${CC:-cc} -std=c11 -Wall -Wextra -Werror -I "$D" \
    tests/rv64/periph/model.c "$D/ptcpwm.c" "$D/pl022.c" -o "$O/model" || { echo "FAIL rv64periph: build"; exit 1; }
timeout 10 "$O/model"
