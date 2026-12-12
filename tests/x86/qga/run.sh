#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-x86qga
mkdir -p "$O"
trap 'rm -f "$O/disk.img"' EXIT
MACHINE=x86_64 sh os/mkdisk.sh "$O/disk.img" > "$O/mkdisk.log" 2>&1 || { cat "$O/mkdisk.log"; exit 1; }
echo 'qemu_ga_enable=YES
ifconfig_eth0="10.0.2.15 netmask 255.255.255.0 up"' > "$O/rc.conf"
out/tfs put "$O/disk.img" "$O/rc.conf" /etc/rc.conf
sh tests/lib/x86vm.sh qga
