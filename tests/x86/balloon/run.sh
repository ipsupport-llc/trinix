#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-x86balloon
mkdir -p "$O"
trap 'rm -f "$O/disk.img"' EXIT
out/trc --target=x86_64 -I os/include -o "$O/fill.tas" tests/x86/balloon/fill.c
out/tas --target=x86_64 -o "$O/fill.o" "$O/fill.tas"
out/tld --target=x86_64 -b 65536 -o "$O/fill" out/x86_64/lib/crt0.o "$O/fill.o" out/x86_64/lib/libc.a
out/tfs mkfs8 "$O/disk.img" 8192 1024 out/x86_64/kernel.elf
for dir in /dev /sbin /proc; do out/tfs mkdir "$O/disk.img" "$dir"; done
out/tfs put "$O/disk.img" "$O/fill" /sbin/init
sh tests/lib/x86vm.sh balloon
