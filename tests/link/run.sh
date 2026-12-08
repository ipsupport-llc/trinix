#!/bin/sh
# Two emulators on one Ethernet segment (trivm --link, docs/NET.md
# "Several cards"), both of machine $1 (trivm or riscv64): guest A with
# the gateway on eth0 and the hub on eth1, guest B with only the hub,
# on eth0. They set addresses, ping each other both ways, B sends
# 200,000 bytes over TCP to A (the sha256 must match), and A still
# reaches the gateway on its other card. The hub takes a trivm and a
# riscv64 guest together too; the CI sets build one machine's world.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) O=out/test-link; emu="-c 2"; bios=out/bios.trx ;;
riscv64) O=out/test-rv64link; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
H=$O/hub
rm -rf "$O"
mkdir -p "$H"
pids=
trap 'if [ -n "$pids" ]; then kill $pids 2>/dev/null; wait $pids 2>/dev/null; fi
      rm -f "$O"/*.img' EXIT
MACHINE=$M sh os/mkdisk.sh "$O/a.img" >/dev/null && cp "$O/a.img" "$O/b.img" || exit 1
out/tfs put "$O/a.img" tests/lib/autologin /etc/autologin &&
    out/tfs put "$O/b.img" tests/lib/autologin /etc/autologin || exit 1

# each side waits for the other with bounded retries, not for time
cat > "$O/a.drv" <<'EOS'
?^New here
ifconfig eth1 10.9.0.1 netmask 255.255.255.0 up
for i in $(seq 1 300); do if ping -c 1 10.9.0.2 >/dev/null 2>&1; then echo A-PING-OK; break; fi; done
?^A-PING-OK
nc -l 5555 < /dev/null > /tmp/got; sha256sum /tmp/got; echo A-GOT
?^A-GOT
ping -c 1 10.0.2.2 | grep -c '1 received' | sed 's/^1$/A-GATEWAY-OK/'
?^A-GATEWAY-OK
ifconfig eth1
shutdown 0
EOS
cat > "$O/b.drv" <<'EOS'
?^New here
ifconfig eth0 10.9.0.2 netmask 255.255.255.0 up
for i in $(seq 1 300); do if ping -c 1 10.9.0.1 >/dev/null 2>&1; then echo B-PING-OK; break; fi; done
?^B-PING-OK
head -c 200000 /bin/sh > /tmp/out; sha256sum /tmp/out
for i in $(seq 1 300); do if nc 10.9.0.1 5555 < /tmp/out 2>/dev/null; then echo B-SENT; break; fi; done
?^B-SENT
shutdown 0
EOS
timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu -n --link "$H" -d "$O/a.img" $bios \
    < "$O/a.drv" > "$O/a.log" 2>&1 &
pa=$!
timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu --link "$H" -d "$O/b.img" $bios \
    < "$O/b.drv" > "$O/b.log" 2>&1 &
pb=$!
pids="$pa $pb"
wait $pa; ra=$?
wait $pb; rb=$?
pids=
fail=0
check() {    # check WHAT FILE REGEX
    if grep -aq "$3" "$2"; then echo "ok   $M link: $1"
    else echo "FAIL $M link: $1 (log $2)"; fail=1; fi
}
check "A has eth0 (gateway) and eth1 (hub)" "$O/a.log" 'eth1 registered, mac 52:55:'
check "B has eth0 on the hub" "$O/b.log" 'eth0 registered, mac 52:55:'
check "A pings B across the hub" "$O/a.log" '^A-PING-OK'
check "B pings A across the hub" "$O/b.log" '^B-PING-OK'
sa=$(grep -aE '^[0-9a-f]{64} +/tmp/got' "$O/a.log" | cut -c1-64)
sb=$(grep -aE '^[0-9a-f]{64} +/tmp/out' "$O/b.log" | cut -c1-64)
if [ -n "$sa" ] && [ "$sa" = "$sb" ]; then echo "ok   $M link: 200,000 bytes over TCP, B to A, sha256 matches"
else echo "FAIL $M link: TCP transfer (sent ${sb:-none}, got ${sa:-none}; logs $O/a.log $O/b.log)"; fail=1; fi
check "A still reaches the gateway on eth0" "$O/a.log" '^A-GATEWAY-OK'
[ $ra -eq 0 ] && [ $rb -eq 0 ] || { echo "FAIL $M link: a guest did not finish (drive $ra, $rb)"; fail=1; }
exit $fail
