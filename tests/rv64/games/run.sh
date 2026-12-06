#!/bin/sh
# tests/rv64/games/run.sh - suite rv64games: the games suite on riscv64 (tests/games/run.sh)
exec sh "$(dirname "$0")/../../games/run.sh" riscv64
