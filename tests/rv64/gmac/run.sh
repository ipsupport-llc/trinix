#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-rv64gmac
mkdir -p "$O"
${CC:-cc} -std=c11 -Wall -Wextra -Werror -I os/kernel/arch/riscv64 \
    tests/rv64/gmac/model.c -o "$O/model"
timeout 10 "$O/model"
