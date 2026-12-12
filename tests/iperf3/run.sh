#!/bin/sh
# tests/iperf3/run.sh - suite rv64iperf3: iperf3 as a package, a trivm
# and a riscv64 on one hub, each a client of the other's server:
#
#     A trivm 10.9.0.1 --hub-- B riscv64 10.9.0.2     (eth1; eth0 the gateway's, for pkg)
#
# Both machines speak iperf3's wire format (ports/iperf3/TRINIX.md): the
# JSON length before each control message, the UDP header and its
# connect message, a state octet and a server's error codes. Each side
# runs TCP, reverse TCP, UDP with 32- and 64-bit counters and -J against
# the other; then a second client while its long test runs (the server
# answers ACCESS_DENIED, -1, as an octet: iperf_accept sends it when a
# control connection is already taken, which on the client is only
# certain once the server is past CREATE_STREAMS, so the probe waits
# for the long test's first interval line, printed in TEST_RUNNING,
# and probes again only while the long client lives -- t's 60 tries
# on 'unable to connect' can outlive a 20-second test and then find
# a free server, and under load a probe's own startup can too (the
# guests' clocks run on while their processes wait for a CPU), so
# the long test runs 120 seconds and is stopped once the probe is
# answered; the long client itself also tries again, as t does, for
# the listener the server reopens between two tests), and a reverse
# test against a second server with --server-bitrate-limit 8K: the
# server's own sending goes over the limit, and its SERVER_ERROR and
# error code IETOTALRATE
# come over the control connection as octets (reverse, so the streams
# the server then closes end with a FIN at the client, not with a reset
# that a sending client could see first; up to three tries all the
# same). Between two tests the server opens its listener again, so a
# client that finds the port closed tries again, as does one whose
# queued connection the closing listener reset ('unable to receive
# control message').
cd "$(dirname "$0")/../.."
N=rv64iperf3
O=out/test-rv64iperf3
H=$O/hub
R=$(cat os/release)
rm -rf "$O"
mkdir -p "$H"
for m in trivm riscv64; do
    grep -q '^package iperf3$' out/mirror/releases/$R/$m/index 2>/dev/null ||
        { echo "FAIL $N: iperf3 not in the $m mirror (make pkgmirror, and TARGET=riscv64)"; exit 1; }
done
cp -R out/mirror "$O/mirror"
TRINIX_NO_TRILM=1 MACHINE=trivm sh os/mkdisk.sh "$O/a.img" >"$O/mkdisk-a.log" 2>&1 &&
    TRINIX_NO_TRILM=1 MACHINE=riscv64 sh os/mkdisk.sh "$O/b.img" >"$O/mkdisk-b.log" 2>&1 ||
    { echo "FAIL $N: mkdisk"; exit 1; }
python3 -I tests/lib/httpdir.py "$O/mirror" >"$O/port" & srv=$!
pids=
trap 'kill $srv $pids 2>/dev/null; wait $srv $pids 2>/dev/null; rm -f "$O"/*.img' EXIT
i=0; while [ ! -s "$O/port" ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i+1)); done
printf 'mirror http://mirror.trinixos.com:%s/\n' "$(cat "$O/port")" >"$O/pkg.conf"
for x in a b; do
    out/tfs put "$O/$x.img" tests/lib/autologin /etc/autologin &&
        out/tfs put "$O/$x.img" "$O/pkg.conf" /etc/pkg.conf || exit 1
done

# drive SELF PEER ADDR TOLD WAIT: one side's script. It listens on
# port WAIT, tells the peer on port TOLD that it is done with the
# peer's servers, and then waits until the peer has told it the same.
drive() {
    X=$1 P=$2
    cat <<EOS
?^New here
ifconfig eth0 10.0.2.15 netmask 255.255.255.0 up
ifconfig eth1 $3 netmask 255.255.255.0 up
pkg update >/dev/null && pkg install iperf3 >/dev/null; echo install status \$?
?^install status
iperf3 --version | head -1 | sed 's/^/$X-VERSION /'
iperf3 -s -p 5201 >/tmp/s1.log 2>&1 &
iperf3 -s -p 5202 --server-bitrate-limit 8K >/tmp/s2.log 2>&1 &
t() { n=\$1; shift; for i in \$(seq 1 60); do iperf3 "\$@" >/tmp/o 2>&1; grep -Eq 'unable to connect to server|unable to receive control message' /tmp/o || break; sleep 1; done; sed "s/^/\$n /" /tmp/o; }
for i in \$(seq 1 900); do if iperf3 -c $P -t 2 >/dev/null 2>&1; then break; fi; sleep 1; done
t $X-TCP -c $P -t 2
t $X-REV -c $P -t 2 -R
t $X-UDP -c $P -t 2 -u -b 1M
t $X-UDP64 -c $P -t 2 -u -b 1M --udp-counters-64bit
t $X-JSON -c $P -t 2 -J; echo "$X-JSONCOUNT \$(grep -c sum_received /tmp/o)"
(for i in \$(seq 1 60); do iperf3 --forceflush -c $P -t 120 >/tmp/long.out 2>&1 & echo \$! >/tmp/long.pid; wait \$!; grep -Eq 'unable to connect to server|unable to receive control message|the server is busy running a test' /tmp/long.out || break; sleep 1; done) & lp=\$!
for i in \$(seq 1 60); do grep -q '0\.00-' /tmp/long.out && break; kill -0 \$lp 2>/dev/null || break; sleep 1; done
for i in \$(seq 1 30); do iperf3 -c $P -t 1 --connect-timeout 5000 >/tmp/busy.out 2>&1; grep -q 'the server is busy running a test' /tmp/busy.out && break; kill -0 \$lp 2>/dev/null || break; sleep 1; done; sed "s/^/$X-BUSY /" /tmp/busy.out; kill \$(cat /tmp/long.pid) 2>/dev/null; wait \$lp
for k in 1 2 3; do t $X-LIMIT -c $P -p 5202 -R -t 6; grep -q 'larger than server limit' /tmp/o && break; done
echo $X""-CLIENT-DONE
?^$X-CLIENT-DONE
nc -l $5 </dev/null >/dev/null & w=\$!
for i in \$(seq 1 900); do if echo done | nc $P $4 >/dev/null 2>&1; then echo $X-TOLD; break; fi; sleep 1; done
?^$X-TOLD
wait \$w; echo $X""-ALL-DONE
?^$X-ALL-DONE
shutdown 0
EOS
}
drive A 10.9.0.2 10.9.0.1 7791 7790 >"$O/a.drv"
drive B 10.9.0.1 10.9.0.2 7790 7791 >"$O/b.drv"
timeout 1500 python3 -I tests/lib/drive.py -t 1400 -- out/trivm -c 2 -n --link "$H" -d "$O/a.img" out/bios.trx \
    <"$O/a.drv" >"$O/a.log" 2>&1 &
pa=$!
timeout 1500 python3 -I tests/lib/drive.py -t 1400 -- out/trivm -m rv64 --no-host-calls -c 2 -n --link "$H" \
    -d "$O/b.img" out/riscv64/bios.elf <"$O/b.drv" >"$O/b.log" 2>&1 &
pb=$!
pids="$pa $pb"
wait $pa; ra=$?
wait $pb; rb=$?
pids=
for x in a b; do sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' "$O/$x.log" >"$O/$x.txt"; done

fail=0
check() {    # check WHAT FILE REGEX
    if grep -aqE "$3" "$2"; then echo "ok   $N: $1"
    else echo "FAIL $N: $1 (no /$3/ in $2)"; fail=1; fi
}
for x in a b; do
    X=$(echo $x | tr ab AB)
    case $x in a) me=trivm; peer=riscv64 ;; b) me=riscv64; peer=trivm ;; esac
    T=$O/$x.txt
    check "$me: the package installs" "$T" '^install status 0$'
    check "$me: iperf 3.22.1" "$T" "^$X-VERSION iperf 3\\.22\\.1"
    check "$me to $peer: TCP" "$T" "^$X-TCP \\[ *[0-9]+\\] +0\\.00-[0-9.]+ +sec +[0-9.]+ [KMG]?Bytes +[0-9.]+ [KMG]?bits/sec.* receiver$"
    check "$me from $peer: TCP reverse (-R)" "$T" "^$X-REV \\[ *[0-9]+\\] +0\\.00-[0-9.]+ +sec +[0-9.]+ [KMG]?Bytes +[0-9.]+ [KMG]?bits/sec.* receiver$"
    check "$me to $peer: UDP, 32-bit counters" "$T" "^$X-UDP .* ms +[0-9]+/[1-9][0-9]* \\([0-9.e+-]+%\\) +receiver$"
    check "$me to $peer: UDP, 64-bit counters" "$T" "^$X-UDP64 .* ms +[0-9]+/[1-9][0-9]* \\([0-9.e+-]+%\\) +receiver$"
    check "$me to $peer: JSON (-J)" "$T" "^$X-JSONCOUNT [1-9]"
    check "$me: $peer's busy server answers ACCESS_DENIED" "$T" "^$X-BUSY .*the server is busy running a test"
    check "$me: $peer's server error code (IETOTALRATE)" "$T" "^$X-LIMIT .*total required bandwidth is larger than server limit"
done
[ $ra -eq 0 ] && [ $rb -eq 0 ] || { echo "FAIL $N: a guest did not finish (trivm $ra, riscv64 $rb; logs $O/*.log)"; fail=1; }
for x in a b; do grep -a "TCP .*\(sender\|receiver\)$" "$O/$x.txt" | sed "s/^/     ($x) /"; done
[ $fail -eq 0 ] && echo "ok   $N (iperf3 between trivm and riscv64: TCP, -R, UDP, -J, busy, a server's error code)"
exit $fail
