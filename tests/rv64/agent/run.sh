#!/bin/sh
# tests/rv64/agent/run.sh - suite rv64agent: the agent suite on riscv64 (tests/agent/run.sh)
exec sh "$(dirname "$0")/../../agent/run.sh" riscv64
