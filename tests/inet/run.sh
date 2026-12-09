#!/bin/sh
# The IPv4 stack in trinix (docs/NET.md): loopback and the NIC through
# the emulator's gateway to servers on 127.0.0.1 (nothing leaves the
# host): ping, TCP both ways, HTTP both ways, names from /etc/hosts, and
# a connection the guest closed while data still came is reset.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
sh tests/inet/protocols.sh || exit 1
case $M in
trivm) O=out/test-inet; emu="-c 2"; bios=out/bios.trx; lib=out/os/lib; link=; ext=trx ;;
riscv64) O=out/test-rv64inet; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf; lib=out/riscv64/lib; link="-b 65536"; ext=elf ;;
*) exit 2 ;;
esac
O=${TEST_INET_OUT:-$O}
D=$O/disk.img
mkdir -p $O
rm -f "$O/ports" "$O/fwd" "$O/firehose" "$O/wire.pcap"
out/trc --target="$M" -I os/include -o "$O/guest.tas" tests/inet/guest.c &&
    out/tas --target="$M" -o "$O/guest.o" "$O/guest.tas" &&
    out/tld --target="$M" $link -o "$O/guest.$ext" "$lib/crt0.o" "$O/guest.o" "$lib/libc.a" || exit 1
MACHINE=$M sh os/mkdisk.sh "$D" >/dev/null || exit 1
hosts=
trap 'if [ -n "$hosts" ]; then kill "$hosts" 2>/dev/null; wait "$hosts" 2>/dev/null; fi
      rm -f "$D" "$D.new"' EXIT
out/tfs put "$D" tests/lib/autologin /etc/autologin || exit 1
out/tfs put "$D" "$O/guest.$ext" /bin/inettest || exit 1
if [ "${INET_LOCAL_ONLY:-0}" = 1 ]; then
    printf '/bin/inettest\n?^FRAG-LO-OK$\n?^TCP-LO-OK$\n?^FRAG-ICMP-OK$\nshutdown 0\n' |
        timeout 90 python3 -I tests/lib/drive.py -- out/trivm $emu -n -d "$D" "$bios" > "$O/console.raw" 2>&1
    rc=$?
    if [ "$rc" -eq 0 ]; then
        echo "ok   $M maximum-size UDP datagram and 512 KiB TCP transfer over loopback"
        echo "ok   $M 20,000-byte ICMP echo through the NIC and gateway"
    else echo "FAIL $M local networking (log $O/console.raw)"; fi
    exit "$rc"
fi
out/tfs put "$D" tests/lib/rc.conf /etc/rc.conf || exit 1    # httpd and dropbear on
python3 -I tests/inet/inet.py "$O" &
hosts=$!
i=0
while [ ! -s "$O/ports" ] && kill -0 "$hosts" 2>/dev/null && [ $i -lt 600 ]; do
    sleep 0.1
    i=$((i + 1))
done
{ read http; read fh; read udp; read bulk; } < "$O/ports" || exit 1
# Give the background listener a bounded number of checks.
listening() {
    printf 'for attempt in $(seq 1 1000); do if netstat | grep -q "[*]:%s "; then echo listening-%s; break; fi; done\n?^listening-%s$\n' "$1" "$1" "$1"
}
if [ "$M" = trivm ]; then
    udp_setup='echo "#include <stdio.h>" > /tmp/g.c
echo "int main(void){for(int i=-1000;i<1000;i++)putchar(i*9);return 0;}" >> /tmp/g.c
cc -o /tmp/g /tmp/g.c; /tmp/g > /tmp/t'
    udp_flags=-T
else
    udp_setup='head -c 1300 /bin/sh > /tmp/t'
    udp_flags=
fi
{ cat <<EOS
ifconfig eth0
ping -c 2 127.0.0.1
ping -c 2 10.0.2.2
sockopttest; echo "sockopttest status \$?"
# Plain nc sends bytes. The UDP case below also checks the tryte view.
seq 1 25000 > /tmp/a
nc -l 7777 < /dev/null > /tmp/got &
$(listening 7777)
nc localhost 7777 < /tmp/a; wait; cmp /tmp/a /tmp/got && echo SAME""-LO
/bin/inettest $udp $bulk
$udp_setup
nc -l -u $udp_flags -w 3 7778 < /dev/null > /tmp/u &
$(listening 7778)
nc -u $udp_flags localhost 7778 < /tmp/t; wait; cmp /tmp/t /tmp/u && echo SAME""-UDP
nc 10.0.2.2 $fh < /dev/null > /dev/null & sleep 2; kill \$!; sleep 8; echo FH""-DONE
wget -q -O - http://10.0.2.2:$http/hi.txt
wget -q -O /tmp/big.txt http://host:$http/big.txt; wc -l < /tmp/big.txt
mkdir /tmp/www; echo guest page > /tmp/www/g.txt; cp /bin/sh /tmp/www/sh
nc -l 9999 < /dev/null > /tmp/hostsays &
$(listening 9999)
httpd -p 8080 -d /tmp/www &
$(listening 8080)
wget -q -O /tmp/sh3 http://127.0.0.1:8080/sh; cmp /tmp/sh3 /bin/sh && echo SAME""-EXE
wget -q -O - http://127.0.0.1:80/health
wait %1; cat /tmp/hostsays
netstat | grep LISTEN
rmmod inet4
shutdown 0
EOS
# (the 100 ms delay is on all the guest's traffic, so riscv64 under a busy
# CI host needs well over 600 s: rc.35's CI stopped at 600)
} | TRIVM_FORWARDS=$O/fwd TRIVM_NET_DELAY_MS=100 TRIVM_NET_PCAP=$O/wire.pcap timeout 1500 python3 -I tests/lib/drive.py -- out/trivm $emu -n -N 0:8080 -N 0:9999 -d $D $bios > $O/console.raw 2>&1
rc=$?
tr -d '\r' < $O/console.raw | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console.log
fail=0
[ "$rc" -eq 0 ] || { echo "FAIL guest exited $rc (log $O/console.log)"; fail=1; }
check() {   # check LABEL TEXT: TEXT must appear in the output
    if grep -qF -- "$2" "$O/console.log"; then echo "ok   $1"
    else echo "FAIL $1: missing '$2'"; fail=1; fi
}
check "eth0 configured" "inet 10.0.2.15  netmask 255.255.255.0"
check "ping loopback" "64 bytes from 127.0.0.1: icmp_seq=2"
check "ping gateway" "64 bytes from 10.0.2.2: icmp_seq=2"
check "socket options and SO_REUSEADDR binds (sockopttest)" "sockopttest: ok"
check "TCP over loopback (140K, cmp)" "SAME-LO"
check "UDP data round trip" "SAME-UDP"
check "maximum-size UDP datagram over loopback" "FRAG-LO-OK"
check "20,000 byte UDP datagram each way" "FRAG-UDP-OK"
check "4 MiB TCP download" "BULK-OK"
# inet4 offers window scale 5 on a byte machine, 1 on trivm (tcp.h)
python3 -I tests/inet/wire.py "$O/wire.pcap" "$udp" "$bulk" $([ "$M" = riscv64 ] && echo 5 || echo 1) || fail=1
check "HTTP from the host" "hello from the host"
check "HTTP by name, 3000 lines" "3000"
check "a program over HTTP" "SAME-EXE"
check "health check from the boot-time httpd" '"status": "ok"'
check "netstat" "*:8080"
check "rmmod refused while in use" "Device or resource busy"
check "HTTP into the guest through -N" "HOST-RESULT ok"
# the closed connection that still received data was reset at once
i=0
while [ ! -s $O/firehose ] && [ $i -lt 400 ]; do sleep 0.1; i=$((i + 1)); done
r=$(cat $O/firehose 2>/dev/null)
case "$r" in
"firehose reset after "[0-2]"."[0-9]" s") echo "ok   a closed connection that still receives is reset ($r)" ;;
*) echo "FAIL a closed connection that still receives is reset: ${r:-no result}"; fail=1 ;;
esac
[ $fail -eq 0 ] && rm -rf $O
exit $fail
