#!/bin/sh
# IPv4 forwarding and static routes: three guests and two hubs,
#
#     A (eth0 10.1.0.2/24) -- hub1 -- (eth0 10.1.0.1/24) R
#     B (eth0 10.2.0.2/24) -- hub2 -- (eth1 10.2.0.1/24) R
#
# The first boot has net.inet4.ip.forwarding=1 on R. A and B ping each
# other through it and move 228,894 bytes (seq 1 40000) over TCP; A sees time exceeded
# with ping -t 1, net unreachable for 10.3.0.9, and reaches B again with
# no default route, only route add -net 10.2.0.0/24 10.1.0.1. The second
# boot leaves forwarding off on R and the same ping from A must fail.
# Guests wait for one another with bounded retries, not for time.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) O=out/test-forward; emu="-c 2"; bios=out/bios.trx ;;
riscv64) O=out/test-rv64forward; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
H1=$O/hub1
H2=$O/hub2
rm -rf "$O"
mkdir -p "$H1" "$H2"
${CC:-cc} -std=c11 -ffreestanding -Wno-missing-declarations -D__trinix_archcheck__ -I os/include \
    -o "$O/host" tests/forward/host.c && "$O/host" || exit 1
pids=
trap 'if [ -n "$pids" ]; then kill $pids 2>/dev/null; wait $pids 2>/dev/null; fi
      rm -f "$O"/*.img' EXIT
MACHINE=$M sh os/mkdisk.sh "$O/a.img" >/dev/null &&
    cp "$O/a.img" "$O/b.img" && cp "$O/a.img" "$O/r.img" || exit 1
printf '%s\n' 'syslogd_enable="NO"' 'ifconfig_eth0="NO"' 'ifconfig_eth1="NO"' > "$O/rc.conf"
for x in a b r; do
    out/tfs put "$O/$x.img" tests/lib/autologin /etc/autologin &&
        out/tfs put "$O/$x.img" "$O/rc.conf" /etc/rc.conf || exit 1
done

cat > "$O/a1.drv" <<'EOS'
?^New here
ifconfig eth0 10.1.0.2 netmask 255.255.255.0 up
route add default 10.1.0.1
for i in $(seq 1 300); do if ping -c 1 10.2.0.2 >/dev/null 2>&1; then echo A-PING-OK; break; fi; done
?^A-PING-OK
nc -l 5555 < /dev/null > /tmp/got; sha256sum /tmp/got; echo A-GOT
?^A-GOT
ping -c 1 -i 500 -t 1 10.2.0.2 | grep 'Time to live exceeded' && echo TTL-OK
?^TTL-OK
ping -c 1 -i 500 10.3.0.9 | grep 'Destination Net Unreachable' && echo UNREACH-OK
?^UNREACH-OK
route | tee /tmp/rt1
grep '^default .*10\.1\.0\.1' /tmp/rt1 && echo ROUTE-DEFAULT-OK
?^ROUTE-DEFAULT-OK
grep '^10\.1\.0\.0 .*C' /tmp/rt1 && echo ROUTE-CONNECTED-OK
?^ROUTE-CONNECTED-OK
route del default && echo ROUTE-DEL-DEFAULT-OK
?^ROUTE-DEL-DEFAULT-OK
route add -net 10.2.0.0/24 10.1.0.1 && echo ROUTE-ADD-OK
?^ROUTE-ADD-OK
route | tee /tmp/rt2
grep '^10\.2\.0\.0 .*10\.1\.0\.1' /tmp/rt2 && echo ROUTE-NET-OK
?^ROUTE-NET-OK
ping -c 1 10.2.0.2 >/dev/null 2>&1 && echo ROUTE-PING-OK
?^ROUTE-PING-OK
route del -net 10.2.0.0/24 && echo ROUTE-DEL-NET-OK
?^ROUTE-DEL-NET-OK
ping -c 1 -i 300 10.2.0.2 >/dev/null 2>&1 || echo ROUTE-DEL-BLOCKS-OK
?^ROUTE-DEL-BLOCKS-OK
route add default 10.1.0.1
for i in $(seq 1 300); do if echo done | nc 10.2.0.2 7777 >/dev/null 2>&1; then echo B-RELEASED; break; fi; done
?^B-RELEASED
for i in $(seq 1 300); do if echo done | nc 10.1.0.1 9999 >/dev/null 2>&1; then echo CTL-SENT; break; fi; done
?^CTL-SENT
shutdown 0
EOS
cat > "$O/r1.drv" <<'EOS'
?^New here
ifconfig eth0 10.1.0.1 netmask 255.255.255.0 up
ifconfig eth1 10.2.0.1 netmask 255.255.255.0 up
sysctl net.inet4.ip.forwarding=1
nc -l 9999 < /dev/null > /tmp/ctl
cat /tmp/ctl
netstat -s
shutdown 0
EOS
cat > "$O/b1.drv" <<'EOS'
?^New here
ifconfig eth0 10.2.0.2 netmask 255.255.255.0 up
route add default 10.2.0.1
for i in $(seq 1 300); do if ping -c 1 10.1.0.2 >/dev/null 2>&1; then echo B-PING-OK; break; fi; done
?^B-PING-OK
seq 1 40000 > /tmp/out; wc -c /tmp/out; sha256sum /tmp/out
for i in $(seq 1 300); do if nc 10.1.0.2 5555 < /tmp/out 2>/dev/null; then echo B-SENT; break; fi; done
?^B-SENT
nc -l 7777 < /dev/null > /tmp/done
shutdown 0
EOS

timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" -d "$O/a.img" $bios \
    < "$O/a1.drv" > "$O/a1.log" 2>&1 &
pa=$!
timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" --link "$H2" -d "$O/r.img" $bios \
    < "$O/r1.drv" > "$O/r1.log" 2>&1 &
pr=$!
timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H2" -d "$O/b.img" $bios \
    < "$O/b1.drv" > "$O/b1.log" 2>&1 &
pb=$!
pids="$pa $pr $pb"
wait $pa; ra=$?
wait $pr; rr=$?
wait $pb; rb=$?
pids=

cat > "$O/r2.drv" <<'EOS'
?^New here
ifconfig eth0 10.1.0.1 netmask 255.255.255.0 up
ifconfig eth1 10.2.0.1 netmask 255.255.255.0 up
nc -l 9999 < /dev/null > /tmp/actl & cpid=$!
for i in $(seq 1 300); do if netstat | grep -q '[*]:9999 '; then echo R-READY; break; fi; done
?^R-READY
wait $cpid
for i in $(seq 1 300); do if echo done | nc 10.2.0.2 7777 >/dev/null 2>&1; then echo R-B-RELEASED; break; fi; done
?^R-B-RELEASED
shutdown 0
EOS
cat > "$O/b2.drv" <<'EOS'
?^New here
ifconfig eth0 10.2.0.2 netmask 255.255.255.0 up
route add default 10.2.0.1
nc -l 7777 < /dev/null > /tmp/bctl & lpid=$!
for i in $(seq 1 300); do if netstat | grep -q '[*]:7777 '; then echo B-READY; break; fi; done
?^B-READY
wait $lpid
shutdown 0
EOS
cat > "$O/a2.drv" <<'EOS'
?^New here
ifconfig eth0 10.1.0.2 netmask 255.255.255.0 up
route add default 10.1.0.1
for i in $(seq 1 300); do if ping -c 1 10.1.0.1 >/dev/null 2>&1; then echo OFF-ROUTER-OK; break; fi; done
?^OFF-ROUTER-OK
ok=0
for i in $(seq 1 3); do if ping -c 1 -i 300 10.2.0.2 >/dev/null 2>&1; then ok=1; fi; done
if [ "$ok" = 0 ]; then echo OFF-BLOCKED; fi
?^OFF-BLOCKED
for i in $(seq 1 300); do if echo done | nc 10.1.0.1 9999 >/dev/null 2>&1; then echo OFF-CTL-SENT; break; fi; done
?^OFF-CTL-SENT
shutdown 0
EOS

timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" --link "$H2" -d "$O/r.img" $bios \
    < "$O/r2.drv" > "$O/r2.log" 2>&1 &
pr=$!
timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H2" -d "$O/b.img" $bios \
    < "$O/b2.drv" > "$O/b2.log" 2>&1 &
pb=$!
pids="$pr $pb"
i=0
while [ $i -lt 600 ]; do
    grep -aq '^R-READY' "$O/r2.log" && grep -aq '^B-READY' "$O/b2.log" && break
    sleep 1
    i=$((i + 1))
done
if [ $i -lt 600 ]; then
    timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H1" -d "$O/a.img" $bios \
        < "$O/a2.drv" > "$O/a2.log" 2>&1 &
    pa=$!
    pids="$pids $pa"
    wait $pa; ra2=$?
else
    echo "FAIL $M forward: router or peer did not become ready" >&2
    touch "$O/a2.log"
    ra2=1
fi
wait $pr; rr2=$?
wait $pb; rb2=$?
pids=

fail=0
check() {    # check WHAT FILE REGEX
    if grep -aq "$3" "$2"; then echo "ok   $M forward: $1"
    else echo "FAIL $M forward: $1 (log $2)"; fail=1; fi
}
check "R has both hub interfaces" "$O/r1.log" 'eth1 registered, mac 52:55:'
check "A pings B through R" "$O/a1.log" '^A-PING-OK'
check "B pings A through R" "$O/b1.log" '^B-PING-OK'
sa=$(grep -aE '^[0-9a-f]{64} +/tmp/got' "$O/a1.log" | cut -c1-64)
sb=$(grep -aE '^[0-9a-f]{64} +/tmp/out' "$O/b1.log" | cut -c1-64)
if [ -n "$sa" ] && [ "$sa" = "$sb" ] && [ "$sa" != e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855 ]; then echo "ok   $M forward: 228,894 bytes (seq 1 40000) over TCP, B to A, sha256 matches"
else echo "FAIL $M forward: TCP transfer (sent ${sb:-none}, got ${sa:-none}; logs $O/a1.log $O/b1.log)"; fail=1; fi
check "ping -t 1 gets time exceeded from R" "$O/a1.log" '^TTL-OK'
check "10.3.0.9 gets net unreachable from R" "$O/a1.log" '^UNREACH-OK'
check "route lists the default route" "$O/a1.log" '^ROUTE-DEFAULT-OK'
check "route lists connected routes" "$O/a1.log" '^ROUTE-CONNECTED-OK'
check "route del default works" "$O/a1.log" '^ROUTE-DEL-DEFAULT-OK'
check "route add -net works" "$O/a1.log" '^ROUTE-ADD-OK'
check "route lists the static /24" "$O/a1.log" '^ROUTE-NET-OK'
check "the /24 alone reaches B" "$O/a1.log" '^ROUTE-PING-OK'
check "route del -net works" "$O/a1.log" '^ROUTE-DEL-NET-OK'
check "deleting the /24 removes connectivity" "$O/a1.log" '^ROUTE-DEL-BLOCKS-OK'
check "forwarded packets are counted" "$O/r1.log" ' [1-9][0-9]* packets forwarded'
check "no-route drops are counted" "$O/r1.log" ' [1-9][0-9]* packets dropped: no route'
check "TTL drops are counted" "$O/r1.log" ' [1-9][0-9]* packets dropped: TTL exceeded'
check "B stays up through the route checks" "$O/a1.log" '^B-RELEASED'
check "with forwarding off A cannot ping B" "$O/a2.log" '^OFF-BLOCKED'
[ $ra -eq 0 ] && [ $rr -eq 0 ] && [ $rb -eq 0 ] || { echo "FAIL $M forward: a first-boot guest did not finish ($ra, $rr, $rb)"; fail=1; }
[ ${ra2:-1} -eq 0 ] && [ $rr2 -eq 0 ] && [ $rb2 -eq 0 ] || { echo "FAIL $M forward: a second-boot guest did not finish (${ra2:-missing}, $rr2, $rb2)"; fail=1; }
exit $fail
