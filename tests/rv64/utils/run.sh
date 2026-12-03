#!/bin/sh
# tests/rv64/utils/run.sh - suite rv64utils: the utils suite on riscv64 (tests/utils/run.sh)
exec sh "$(dirname "$0")/../../utils/run.sh" riscv64
