#!/bin/sh
# tests/rv64/jail/run.sh - suite rv64jail: the jail suite on riscv64 (tests/jail/run.sh)
exec sh "$(dirname "$0")/../../jail/run.sh" riscv64
