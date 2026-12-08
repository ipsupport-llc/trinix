#!/bin/sh
# tests/rv64/posix/run.sh - suite rv64posix: the posix suite on riscv64 (tests/posix/run.sh)
exec sh "$(dirname "$0")/../../posix/run.sh" riscv64
