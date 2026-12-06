#!/bin/sh
# tests/rv64/sysupdate/run.sh - suite rv64sysupdate: the sysupdate suite on riscv64 (tests/sysupdate/run.sh)
exec sh "$(dirname "$0")/../../sysupdate/run.sh" riscv64
