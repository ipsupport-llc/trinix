#!/bin/sh
# tests/x86/enc/run.sh - suite x86enc: every x86-64 instruction the
# crypto work added to tas (ROL/ROR, BSWAP, ADC/SBB, CMOVcc, the
# AES-NI, PCLMULQDQ, SHA-NI, SSSE3 and SSE2 packed forms, CPUID,
# MUL's 128-bit product), assembled by tas and by the host's clang
# (its integrated assembler for x86_64) and compared byte for byte
# (enc.py, the bytes read back with objdump). Host-side, seconds;
# without clang or objdump it only reports it did not run.
cd "$(dirname "$0")/../../.."
[ -x out/tas ] && [ -x out/tld ] || { echo "FAIL x86enc: no out/tas or out/tld (make toolchain)"; exit 1; }
command -v clang >/dev/null 2>&1 && command -v objdump >/dev/null 2>&1 || {
    echo "x86enc: not run (no clang or objdump on the host)"; exit 0; }
mkdir -p out/test-x86enc
if python3 -I tests/x86/enc/enc.py; then echo "ok   x86enc (tas x86-64 encodings byte-identical to clang's)"; exit 0; fi
echo "FAIL x86enc"; exit 1
