#!/bin/sh
# In-guest DHCP over the emulator NIC, with no host socket listeners.
set -eu
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case "$M" in
    trivm) O=out/test-dhcp; bios=out/bios.trx; set -- ;;
    riscv64) O=out/test-rv64dhcp; bios=out/riscv64/bios.elf; set -- -m rv64 --no-host-calls ;;
    *) exit 2 ;;
esac
mkdir -p "$O"
D=$O/root.img
trap 'rm -f "$D" "$D.new"' EXIT
MACHINE=$M sh os/mkdisk.sh "$D" >"$O/disk.log" 2>&1
out/tfs put "$D" tests/lib/autologin /etc/autologin
# dhclient's records go to the kernel log while syslogd is off (this
# suite tests dhclient, and syslogd keeps info records out of its file)
printf '%s\n' 'syslogd_enable="NO"' >"$O/rc.conf"
out/tfs put "$D" "$O/rc.conf" /etc/rc.conf

boot()
{
    name=$1 lease=$2 args=$3
    shift 3
    if ! TRIVM_DHCP_LEASE=$lease TRIVM_NET_PCAP=$O/$name.pcap \
        timeout 900 python3 -I tests/lib/drive.py -t 300 -- \
        out/trivm "$@" -n -B "$args" -d "$D" "$bios" >"$O/$name.log" 2>&1; then
        echo "FAIL $M DHCP $name (log $O/$name.log)"
        exit 1
    fi
}

boot lease 8 '' "$@" <<'EOS'
?Type 'help'
ifconfig eth0
?inet 10\.0\.2\.15  netmask 255\.255\.255\.0
dmesg | grep 'net: eth0 registered'
?net: eth0 registered, mac 52:54:00:12:34:56
route
?^default +10\.0\.2\.2$
cat /etc/resolv.conf
?^nameserver 10\.0\.2\.3$
ping -c 1 10.0.2.2
?64 bytes from 10\.0\.2\.2:
for i in $(seq 1 12); do dmesg | grep 'eth0: renewed' && break; sleep 1; done
?dhclient\[[0-9]+\]: eth0: renewed 10\.0\.2\.15 for 8 seconds
ifconfig eth0 netmask 255.255.255.255
for i in $(seq 1 12); do dmesg | grep 'eth0: rebound' && break; sleep 1; done
?dhclient\[[0-9]+\]: eth0: rebound 10\.0\.2\.15 for 8 seconds
dhclient -r eth0 && dmesg | grep 'eth0: released'
?dhclient\[[0-9]+\]: eth0: released 10\.0\.2\.15
ifconfig eth0 | grep 'inet ' || echo no-address
?^no-address$
route | grep '^default' || echo no-route
?^no-route$
test ! -f /etc/resolv.conf && echo no-resolver
?^no-resolver$
shutdown 0
EOS
python3 -I tests/dhcp/wire.py "$O/lease.pcap"
echo "ok   $M DHCP lease, mask, route, resolver, T1 renewal, T2 rebinding and release"

boot absent 0 '' "$@" <<'EOS'
?Type 'help'
dmesg | grep 'no DHCP lease'
?dhclient\[[0-9]+\]: eth0: no DHCP lease \(timed out\)
ifconfig eth0 | grep 'inet ' || echo no-address
?^no-address$
shutdown 0
EOS
echo "ok   $M DHCP no server: boot proceeds after a bounded wait"

boot static 0 'ip=10.0.2.15::10.0.2.2:255.255.255.0::eth0:off dns=10.0.2.3' "$@" <<'EOS'
?Type 'help'
ifconfig eth0
?inet 10\.0\.2\.15  netmask 255\.255\.255\.0
route
?^default +10\.0\.2\.2$
cat /etc/resolv.conf
?^nameserver 10\.0\.2\.3$
dmesg | grep 'dhclient' || echo no-dhcp
?^no-dhcp$
ping -c 1 10.0.2.2
?64 bytes from 10\.0\.2\.2:
shutdown 0
EOS
echo "ok   $M firmware ip= and dns= configure eth0 without DHCP"

printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="DHCP"' >"$O/rc.conf"
out/tfs put "$D" "$O/rc.conf" /etc/rc.conf
boot policy 8 'ip=10.0.2.99::10.0.2.1:255.255.255.0::eth0:off dns=10.0.2.1' "$@" <<'EOS'
?Type 'help'
ifconfig eth0
?inet 10\.0\.2\.15  netmask 255\.255\.255\.0
route
?^default +10\.0\.2\.2$
dhclient -r eth0
shutdown 0
EOS
printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="inet 10.0.2.15 netmask 255.255.255.0 up"' \
    'defaultrouter="10.0.2.2"' >"$O/rc.conf"
out/tfs put "$D" "$O/rc.conf" /etc/rc.conf
boot local 0 '' "$@" <<'EOS'
?Type 'help'
ifconfig eth0
?inet 10\.0\.2\.15  netmask 255\.255\.255\.0
route
?^default +10\.0\.2\.2$
dmesg | grep 'dhclient' || echo no-dhcp
?^no-dhcp$
shutdown 0
EOS
echo "ok   $M rc.conf selects DHCP and static configuration"
