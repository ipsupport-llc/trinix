#!/bin/sh
# tests/router/run.sh [trivm|riscv64] - suites router and rv64router: a
# home router from /etc/rc.conf alone (dhcpd(8), dnsfwd(8), NAT):
#
#     U 10.0.0.53 --hub1-- eth0 10.0.0.1  R  eth1 192.168.77.1 --hub2-- C (DHCP)
#
# U is the upstream name server (tests/router/fakedns.c, built on U with
# cc: every name is 10.0.0.53, nx.test does not exist) and has no route
# to the LAN, so C reaches it only through R's NAT. R serves DHCP on
# eth1 and forwards DNS to the server of its /etc/resolv.conf. C gets
# its address, router and name server from R, pings u.test by name
# twice (U must see one query: the second answer is R's cache), fails
# on nx.test, and gets its address again after a release, with R's
# dhcpd restarted in between (the lease file keeps it).
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) O=out/test-router; emu="-c 2"; bios=out/bios.trx; N=router ;;
riscv64) O=out/test-rv64router; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf; N=rv64router ;;
*) exit 2 ;;
esac
H1=$O/hub1
H2=$O/hub2
rm -rf "$O"
mkdir -p "$H1" "$H2"
fail=0
pids=
trap 'if [ -n "$pids" ]; then kill $pids 2>/dev/null; wait $pids 2>/dev/null; fi
      rm -f "$O"/*.img' EXIT
MACHINE=$M sh os/mkdisk.sh "$O/u.img" >/dev/null &&
    cp "$O/u.img" "$O/r.img" && cp "$O/u.img" "$O/c.img" || exit 1
for x in u r c; do out/tfs put "$O/$x.img" tests/lib/autologin /etc/autologin || exit 1; done
printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="inet 10.0.0.53 netmask 255.255.255.0"' > "$O/u.conf"
printf '%s\n' 'ifconfig_eth0="inet 10.0.0.1 netmask 255.255.255.0"' \
    'ifconfig_eth1="inet 192.168.77.1 netmask 255.255.255.0"' 'gateway_enable="YES"' 'pf_enable="YES"' \
    'dhcpd_enable="YES"' 'dhcpd_ifaces="eth1"' 'dnsfwd_enable="YES"' > "$O/r.conf"
printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="NO"' > "$O/c.conf"
printf 'nameserver 10.0.0.53\n' > "$O/resolv.conf"
cat > "$O/pf.conf" <<'EOF'
nat on eth0 from 192.168.77.0/24 to any -> (eth0)
pass out
EOF
cat > "$O/dhcpd.conf" <<'EOF'
# the LAN of the router suite
subnet 192.168.77.0 netmask 255.255.255.0 {
	range 192.168.77.100 192.168.77.150;
	option domain-name "lan.test";
	default-lease-time 600;
}
EOF
out/tfs put "$O/u.img" "$O/u.conf" /etc/rc.conf && out/tfs put "$O/u.img" tests/router/fakedns.c /tmp/fakedns.c &&
    out/tfs put "$O/r.img" "$O/r.conf" /etc/rc.conf && out/tfs put "$O/r.img" "$O/pf.conf" /etc/pf.conf &&
    out/tfs put "$O/r.img" "$O/dhcpd.conf" /etc/dhcpd.conf && out/tfs put "$O/r.img" "$O/resolv.conf" /etc/resolv.conf &&
    out/tfs put "$O/c.img" "$O/c.conf" /etc/rc.conf || exit 1

cat > "$O/u.drv" <<'EOS'
?^New here
cc -o /tmp/fakedns /tmp/fakedns.c && echo U-BUILT
?^U-BUILT
/tmp/fakedns &
?^FAKEDNS-UP
nc -l 7777 < /dev/null > /tmp/done
shutdown 0
EOS
cat > "$O/r.drv" <<'EOS'
?^New here
service dhcpd status; service dnsfwd status
nc -l 7778 < /dev/null > /tmp/one
cat /var/db/dhcpd.leases
service dhcpd restart && echo R-RESTARTED
?^R-RESTARTED
nc -l 7779 < /dev/null > /tmp/two
nc -l 7780 < /dev/null > /tmp/done
cat /var/db/dhcpd.leases | sed 's/^/R-LEASE2 /'
grep dhcpd /var/log/messages | sed 's/^/R-SYSLOG /'
shutdown 0
EOS
cat > "$O/c.drv" <<'EOS'
?^New here
for i in $(seq 1 120); do if dhclient eth0 >/dev/null 2>&1; then echo C-DHCP-OK; break; fi; sleep 2; done
?^C-DHCP-OK
ifconfig eth0 | grep inet | sed 's/^ */C-ADDR1 /'
grep nameserver /etc/resolv.conf | sed 's/^/C-RESOLV /'
route | grep '^default' | sed 's/^/C-ROUTE /'
for i in $(seq 1 120); do if ping -c 1 u.test >/dev/null 2>&1; then echo C-PING-NAME-OK; break; fi; sleep 1; done
?^C-PING-NAME-OK
ping -c 1 u.test >/dev/null 2>&1 && echo C-PING-AGAIN-OK
ping -c 1 nx.test; echo "C-NX rc=$?"
?^C-NX
for i in $(seq 1 300); do if echo one | nc 192.168.77.1 7778 >/dev/null 2>&1; then echo C-TOLD-R; break; fi; sleep 1; done
?^C-TOLD-R
for i in $(seq 1 300); do if echo two | nc 192.168.77.1 7779 >/dev/null 2>&1; then echo C-R-RESTARTED; break; fi; sleep 1; done
?^C-R-RESTARTED
dhclient -r eth0; ifconfig eth0 | grep -c inet | sed 's/^/C-RELEASED /'
for i in $(seq 1 60); do if dhclient eth0 >/dev/null 2>&1; then echo C-DHCP2-OK; break; fi; sleep 2; done
?^C-DHCP2-OK
ifconfig eth0 | grep inet | sed 's/^ */C-ADDR2 /'
for i in $(seq 1 300); do if echo done | nc 10.0.0.53 7777 >/dev/null 2>&1; then echo C-U-RELEASED; break; fi; sleep 1; done
?^C-U-RELEASED
for i in $(seq 1 300); do if echo done | nc 192.168.77.1 7780 >/dev/null 2>&1; then echo C-R-RELEASED; break; fi; sleep 1; done
?^C-R-RELEASED
shutdown 0
EOS

timeout 1200 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" --link "$H2" -d "$O/r.img" $bios \
    < "$O/r.drv" > "$O/r.log" 2>&1 &
pr=$!
timeout 1200 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" -d "$O/u.img" $bios \
    < "$O/u.drv" > "$O/u.log" 2>&1 &
pu=$!
timeout 1200 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H2" -d "$O/c.img" $bios \
    < "$O/c.drv" > "$O/c.log" 2>&1 &
pc=$!
pids="$pr $pu $pc"
wait $pc; rc=$?
wait $pu; ru=$?
wait $pr; rr=$?
pids=
for x in u r c; do sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' "$O/$x.log" > "$O/$x.txt"; done

check() {    # check WHAT FILE REGEX
    if grep -aqE "$3" "$2"; then echo "ok   $N: $1"
    else echo "FAIL $N: $1 (no /$3/ in $2)"; fail=1; fi
}
check "rc.conf starts dhcpd" "$O/r.txt" '^dhcpd is running as pid'
check "rc.conf starts dnsfwd" "$O/r.txt" '^dnsfwd is running as pid'
check "C gets an address of the range by DHCP" "$O/c.txt" '^C-ADDR1 inet 192\.168\.77\.1[0-4][0-9] '
check "with R as its name server (dnsfwd)" "$O/c.txt" '^C-RESOLV nameserver 192\.168\.77\.1$'
check "and R as its router" "$O/c.txt" '^C-ROUTE default +192\.168\.77\.1'
check "C pings U by name: DNS through dnsfwd, ICMP through NAT" "$O/c.txt" '^C-PING-NAME-OK'
check "and again" "$O/c.txt" '^C-PING-AGAIN-OK'
check "a name that does not exist fails" "$O/c.txt" '^C-NX rc=[1-9]'
q=$(grep -ac '^FAKEDNS-Q u\.test$' "$O/u.txt")
if [ "$q" = 1 ]; then echo "ok   $N: U saw u.test once: the second answer came from dnsfwd's cache"
else echo "FAIL $N: U saw u.test $q times (want 1: the cache)"; fail=1; fi
check "the lease is in /var/db/dhcpd.leases" "$O/r.txt" '^192\.168\.77\.1[0-4][0-9] [0-9a-f:]{17} [0-9]+ -$'
check "a release takes the address away" "$O/c.txt" '^C-RELEASED 0$'
a1=$(sed -n 's/^C-ADDR1 inet \([0-9.]*\) .*/\1/p' "$O/c.txt" | head -1)
a2=$(sed -n 's/^C-ADDR2 inet \([0-9.]*\) .*/\1/p' "$O/c.txt" | head -1)
if [ -n "$a1" ] && [ "$a1" = "$a2" ]; then echo "ok   $N: after dhcpd's restart and a release C gets $a1 again"
else echo "FAIL $N: C's address again (first ${a1:-none}, then ${a2:-none})"; fail=1; fi
check "dhcpd logs the ACK to syslogd" "$O/r.txt" '^R-SYSLOG .*dhcpd\[[0-9]+\]: DHCPACK on 192\.168\.77\.1[0-4][0-9] to [0-9a-f:]{17} .* via eth1'
check "and the release" "$O/r.txt" '^R-SYSLOG .*DHCPRELEASE of 192\.168\.77\.1[0-4][0-9]'
[ $ru -eq 0 ] && [ $rr -eq 0 ] && [ $rc -eq 0 ] || { echo "FAIL $N: a guest did not finish (U $ru, R $rr, C $rc; logs $O/*.log)"; fail=1; }
[ $fail -eq 0 ] && echo "ok   $N (DHCP leases, renewal after a restart, DNS forwarding with its cache, NAT, all from rc.conf)"
exit $fail
