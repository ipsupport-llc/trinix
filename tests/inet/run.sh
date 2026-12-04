#!/bin/sh
# The IPv4 stack in trinix (docs/NET.md): loopback and the NIC through
# the emulator's gateway to servers on 127.0.0.1 (nothing leaves the
# host): ping, TCP both ways, HTTP both ways, names from /etc/hosts, and
# a connection the guest closed while data still came is reset.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) O=out/test-inet; emu="-c 2"; bios=out/bios.trx ;;
riscv64) O=out/test-rv64inet; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
O=${TEST_INET_OUT:-$O}
D=$O/disk.img
mkdir -p $O
rm -f $O/ports $O/fwd $O/firehose
MACHINE=$M sh os/mkdisk.sh $D >/dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs put $D tests/lib/rc.conf /etc/rc.conf     # httpd and dropbear on (/etc/rc.d)
python3 -I tests/inet/inet.py $O &
hosts=$!
trap 'kill "$hosts" 2>/dev/null; wait "$hosts" 2>/dev/null; rm -f "$D" "$D.new"' EXIT
i=0
while [ ! -s $O/ports ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
{ read http; read fh; } < $O/ports || exit 1
# wait in trinix until a port listens (netstat), then go on
listening() { printf 'while ! netstat | grep -q "[*]:%s "; do :; done; echo listening-%s\n?^listening-%s$\n' $1 $1 $1; }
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
# Plain nc sends bytes. The UDP case below also checks the tryte view.
seq 1 25000 > /tmp/a
nc -l 7777 < /dev/null > /tmp/got &
$(listening 7777)
nc localhost 7777 < /tmp/a; wait; cmp /tmp/a /tmp/got && echo SAME""-LO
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
} | TRIVM_FORWARDS=$O/fwd timeout 600 python3 -I tests/lib/drive.py -- out/trivm $emu -n -N 0:8080 -N 0:9999 -d $D $bios > $O/console.raw 2>&1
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
check "TCP over loopback (140K, cmp)" "SAME-LO"
check "UDP data round trip" "SAME-UDP"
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
