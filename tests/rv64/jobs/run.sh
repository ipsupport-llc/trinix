#!/bin/sh
# tests/rv64/jobs/run.sh - suite rv64jobs: the jobs suite on riscv64 (tests/jobs/run.sh)
exec sh "$(dirname "$0")/../../jobs/run.sh" riscv64
