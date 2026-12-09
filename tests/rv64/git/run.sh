#!/bin/sh
# tests/rv64/git/run.sh - suite rv64git: the git suite on riscv64 (tests/git/run.sh)
exec sh "$(dirname "$0")/../../git/run.sh" riscv64
