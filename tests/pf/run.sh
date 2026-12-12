#!/bin/sh
# tests/pf/run.sh [trivm|riscv64] - suites pf and rv64pf: the packet
# filter and NAT (os/modules/inet4/pf.h, pfctl(8)) between three guests
# on two hubs, every one set up by /etc/rc.conf at boot (rc.net's
# static_routes and gateway_enable, the pf service):
#
#     A 10.0.0.2 --hub1-- eth0 10.0.0.1  R  eth1 192.168.7.1 --hub2-- W 192.168.7.2
#
# R forwards and NATs the LAN out of eth1, blocks what comes in on eth1
# unless it is an answer, an echo request or the rdr of its port 8080 to
# A's port 80 (block-policy return). W has no route to 10.0.0.0/24, so
# A reaches it only through NAT; W forwards 172.16.0.0/16 to a router
# that is not there, so a ping from A with TTL 2 dies at W, and W's time
# exceeded comes back to A only if R translates the error.
# First the host test of the same code (tests/pf/host.c).
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) O=out/test-pf; emu="-c 2"; bios=out/bios.trx; N=pf ;;
riscv64) O=out/test-rv64pf; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf; N=rv64pf ;;
*) exit 2 ;;
esac
H1=$O/hub1
H2=$O/hub2
rm -rf "$O"
mkdir -p "$H1" "$H2"
fail=0
if [ $M = trivm ]; then
    ${CC:-cc} -std=c11 -ffreestanding -Wno-missing-declarations -D__trinix_archcheck__ -I os/include \
        -o "$O/host" tests/pf/host.c && "$O/host" || fail=1
fi
pids=
trap 'if [ -n "$pids" ]; then kill $pids 2>/dev/null; wait $pids 2>/dev/null; fi
      rm -f "$O"/*.img' EXIT
MACHINE=$M sh os/mkdisk.sh "$O/a.img" >/dev/null &&
    cp "$O/a.img" "$O/r.img" && cp "$O/a.img" "$O/w.img" || exit 1
for x in a r w; do out/tfs put "$O/$x.img" tests/lib/autologin /etc/autologin || exit 1; done
printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="inet 10.0.0.2 netmask 255.255.255.0"' \
    'defaultrouter="10.0.0.1"' > "$O/a.conf"
printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="inet 10.0.0.1 netmask 255.255.255.0"' \
    'ifconfig_eth1="inet 192.168.7.1 netmask 255.255.255.0"' 'defaultrouter="192.168.7.2"' \
    'gateway_enable="YES"' 'pf_enable="YES"' > "$O/r.conf"
printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="inet 192.168.7.2 netmask 255.255.255.0"' \
    'gateway_enable="YES"' 'static_routes="far"' 'route_far="-net 172.16.0.0/16 192.168.7.99"' > "$O/w.conf"
cat > "$O/pf.conf" <<'EOF'
# R: NAT for the LAN, nothing in from the uplink but answers
lan_if = "eth0"
ext_if = "eth1"
set skip on lo
set block-policy return
nat on $ext_if from 10.0.0.0/24 to any -> ($ext_if)
rdr on $ext_if proto tcp from any to ($ext_if) port 8080 -> 10.0.0.2 port 80
block in on $ext_if
pass out
pass in on $lan_if
pass in on $ext_if proto icmp icmp-type echoreq
pass in on $ext_if proto tcp to 10.0.0.2 port { 80 }
EOF
out/tfs put "$O/a.img" "$O/a.conf" /etc/rc.conf && out/tfs put "$O/r.img" "$O/r.conf" /etc/rc.conf &&
    out/tfs put "$O/w.img" "$O/w.conf" /etc/rc.conf && out/tfs put "$O/r.img" "$O/pf.conf" /etc/pf.conf || exit 1

cat > "$O/a.drv" <<'EOS'
?^New here
nc -l 80 > /tmp/rdr & echo A-UP
?^A-UP
route | grep -q '^default .*10\.0\.0\.1' && echo A-ROUTE-OK
for i in $(seq 1 300); do if ping -c 1 192.168.7.2 >/dev/null 2>&1; then echo A-PING-W-OK; break; fi; done
?^A-PING-W-OK
seq 1 40000 > /tmp/out; wc -c /tmp/out; sha256sum /tmp/out
for i in $(seq 1 300); do if nc 192.168.7.2 5555 < /tmp/out 2>/dev/null; then echo A-TCP-SENT; break; fi; done
?^A-TCP-SENT
ping -c 1 -i 500 -t 2 172.16.0.9 | grep 'Time to live exceeded' && echo A-TTL-OK
?^A-TTL-OK
for i in $(seq 1 600); do if grep -q via-rdr /tmp/rdr 2>/dev/null; then echo A-RDR-GOT; break; fi; echo udp-hello | nc -u -w 1 192.168.7.2 6000 >/dev/null 2>&1; done
?^A-RDR-GOT
for i in $(seq 1 300); do if echo done | nc 192.168.7.2 7777 >/dev/null 2>&1; then echo A-W-RELEASED; break; fi; done
?^A-W-RELEASED
for i in $(seq 1 300); do if echo done | nc 10.0.0.1 9999 >/dev/null 2>&1; then echo A-R-RELEASED; break; fi; done
?^A-R-RELEASED
shutdown 0
EOS
cat > "$O/r.drv" <<'EOS'
?^New here
sysctl net.inet4.ip.forwarding
pfctl -s info | head -1
pfctl -nf /etc/pf.conf && echo R-PARSE-OK
printf 'ext_if = "eth1"\npass in on $ext_if from 10.0.0.0/33\nblock in on $nosuch\n' > /tmp/bad.conf
pfctl -nf /tmp/bad.conf; echo "R-BAD rc=$?"
nc -l 9999 < /dev/null > /tmp/ctl
pfctl -s nat
pfctl -vs rules
pfctl -vs state
pfctl -s info
pfctl -d
pfctl -s info | head -1
shutdown 0
EOS
cat > "$O/w.drv" <<'EOS'
?^New here
route | grep -q '^172\.16\.0\.0 .*192\.168\.7\.99' && echo W-STATIC-OK
route | grep -c '^default' | sed 's/^/W-DEFAULTS /'
nc -l 5555 > /tmp/got; sha256sum /tmp/got; echo W-GOT
?^W-GOT
nc -l -u 6000 > /tmp/u & upid=$!
for i in $(seq 1 120); do if grep -q udp-hello /tmp/u 2>/dev/null; then echo W-UDP-GOT; break; fi; sleep 1; done; kill $upid
?^W-UDP-GOT
ping -c 1 192.168.7.1 >/dev/null 2>&1 && echo W-PING-R-OK
nc -w 5 192.168.7.1 9999 < /dev/null; echo "W-BLOCKED rc=$?"
?^W-BLOCKED
for i in $(seq 1 300); do if echo via-rdr | nc 192.168.7.1 8080 >/dev/null 2>&1; then echo W-RDR-SENT; break; fi; done
?^W-RDR-SENT
nc -l 7777 < /dev/null > /tmp/done
shutdown 0
EOS

timeout 900 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" --link "$H2" -d "$O/r.img" $bios \
    < "$O/r.drv" > "$O/r.log" 2>&1 &
pr=$!
timeout 900 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H2" -d "$O/w.img" $bios \
    < "$O/w.drv" > "$O/w.log" 2>&1 &
pw=$!
timeout 900 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" -d "$O/a.img" $bios \
    < "$O/a.drv" > "$O/a.log" 2>&1 &
pa=$!
pids="$pr $pw $pa"
wait $pa; ra=$?
wait $pw; rw=$?
wait $pr; rr=$?
pids=
for x in a r w; do sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' "$O/$x.log" > "$O/$x.txt"; done

check() {    # check WHAT FILE REGEX
    if grep -aqE "$3" "$2"; then echo "ok   $N: $1"
    else echo "FAIL $N: $1 (no /$3/ in $2)"; fail=1; fi
}
check "rc.conf: gateway_enable turns forwarding on" "$O/r.txt" '^net\.inet4\.ip\.forwarding = 1'
check "rc.conf: pf_enable loads /etc/pf.conf and enables pf" "$O/r.txt" '^Status: Enabled'
check "rc.conf: defaultrouter on A" "$O/a.txt" '^A-ROUTE-OK'
check "rc.conf: static_routes on W" "$O/w.txt" '^W-STATIC-OK'
check "W has no default route (only NAT brings A's packets back)" "$O/w.txt" '^W-DEFAULTS 0'
check "pfctl -n checks the file" "$O/r.txt" '^R-PARSE-OK'
check "a bad prefix is an error with its line" "$O/r.txt" 'tmp/bad.conf:2: bad address or port'
check "an unknown macro is an error" "$O/r.txt" "tmp/bad.conf:3: no such macro near 'nosuch'"
check "a file with errors loads nothing (exit 1)" "$O/r.txt" '^R-BAD rc=1'
check "A pings W through NAT" "$O/a.txt" '^A-PING-W-OK'
sa=$(grep -aE '^[0-9a-f]{64} +/tmp/out' "$O/a.txt" | cut -c1-64)
sw=$(grep -aE '^[0-9a-f]{64} +/tmp/got' "$O/w.txt" | cut -c1-64)
if [ -n "$sa" ] && [ "$sa" = "$sw" ] && [ "$sa" != e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855 ]; then echo "ok   $N: 228,894 bytes (seq 1 40000) over TCP from A to W through NAT, sha256 matches"
else echo "FAIL $N: TCP through NAT (sent ${sa:-none}, got ${sw:-none})"; fail=1; fi
check "UDP from A reaches W through NAT" "$O/w.txt" '^W-UDP-GOT'
check "W's time exceeded comes back to A through NAT" "$O/a.txt" '^A-TTL-OK'
check "W may ping R (pass icmp-type echoreq)" "$O/w.txt" '^W-PING-R-OK'
check "W's connection to R's port 9999 is refused by block return, though R listens" "$O/w.txt" '^W-BLOCKED rc=1'
check "rdr: W reaches A's port 80 at R's port 8080" "$O/a.txt" '^A-RDR-GOT'
check "pfctl -s nat shows the rules" "$O/r.txt" '^nat on eth1 from 10\.0\.0\.0/24 to any -> \(eth1\)'
check "pfctl -s nat shows the rdr" "$O/r.txt" '^rdr on eth1 proto tcp from any to \(eth1\) port 8080 -> 10\.0\.0\.2 port 80'
check "pfctl -vs rules counts what the block rule stopped" "$O/r.txt" '^block return in on eth1 all'
check "the block rule has packets" "$O/r.txt" 'Packets: [1-9]'
check "pfctl -s state shows a NAT state" "$O/r.txt" '^eth1 +tcp +192\.168\.7\.1:[0-9]+ \(10\.0\.0\.2:[0-9]+\) -> 192\.168\.7\.2:7777'
check "pfctl -s info counts blocked packets" "$O/r.txt" '^  blocked +[1-9]'
check "pfctl -d disables" "$O/r.txt" '^Status: Disabled'
[ $ra -eq 0 ] && [ $rr -eq 0 ] && [ $rw -eq 0 ] || { echo "FAIL $N: a guest did not finish (A $ra, R $rr, W $rw; logs $O/*.log)"; fail=1; }
[ $fail -eq 0 ] && echo "ok   $N (NAT for TCP, UDP, echo and ICMP errors; rdr; filtering with states and block return; pfctl; rc.conf routing and the pf service)"
exit $fail
