#!/bin/sh
# tcpdump as a package: install, live filters, errors, savefile -w/-r.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=tcpdump; O=out/test-tcpdump; D=$O.img; emu="-c 2"; boot=out/bios.trx; t=900 ;;
riscv64) N=rv64tcpdump; O=out/test-rv64tcpdump; D=$O.img; emu="-m rv64 --no-host-calls -c 2"; boot=out/riscv64/bios.elf; t=900 ;;
*) exit 2 ;;
esac
R=$(cat os/release); rm -rf $O; mkdir -p $O
[ -f out/mirror/releases/$R/$M/index ] || { echo "FAIL $N: no out/mirror (make mirror)"; exit 1; }
grep -q '^package tcpdump$' out/mirror/releases/$R/$M/index || { echo "FAIL $N: tcpdump not in mirror index"; exit 1; }
cp -R out/mirror $O/mirror
python3 tests/tcpdump/fields.py make $O/fields.pcap || { echo "FAIL $N: fields.pcap"; exit 1; }
TRINIX_NO_TRILM=1 MACHINE=$M sh os/mkdisk.sh $D >$O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs putb $D $O/fields.pcap /tmp/fields.pcap
python3 -I tests/lib/httpdir.py $O/mirror >$O/port & srv=$!
trap 'kill $srv 2>/dev/null; wait $srv 2>/dev/null' EXIT
i=0; while [ ! -s $O/port ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i+1)); done
printf 'mirror http://mirror.trinixos.com:%s/\n' $(cat $O/port) >$O/pkg.conf
out/tfs put $D $O/pkg.conf /etc/pkg.conf
U=http://mirror.trinixos.com:$(cat $O/port)
timeout $t python3 -I tests/lib/drive.py -t $((t-5)) -- out/trivm $emu -n -d $D $boot >$O/console.raw 2>&1 <<EOS
ifconfig eth0 10.0.2.15 netmask 255.255.255.0 up
pkg update >/dev/null && pkg install tcpdump >/dev/null; echo install status \$?
?^install status
tcpdump --version 2>&1 | head -1
tcpdump -D 2>&1
iftest; echo iftest status \$?
tcpdump -i eth0 -nn -c 2 icmp >/tmp/icmp.out 2>/tmp/icmp.err & p=\$!
until grep -q listening /tmp/icmp.err; do sleep 1; done
while kill -0 \$p 2>/dev/null; do ping -c 1 10.0.2.2 >/dev/null; done; wait \$p
cat /tmp/icmp.out; echo ICMPERR; cat /tmp/icmp.err; echo ICMP""-DONE
?^ICMP-DONE
tcpdump -i eth0 -nn -c 1 udp port 53 >/tmp/udp.out 2>/tmp/udp.err & p=\$!
until grep -q listening /tmp/udp.err; do sleep 1; done
while kill -0 \$p 2>/dev/null; do printf x | nc -u -w 1 10.0.2.2 53 >/dev/null 2>&1; done; wait \$p
cat /tmp/udp.out; echo UDPERR; cat /tmp/udp.err; echo UDP""-DONE
?^UDP-DONE
tcpdump -i eth0 -nn -c 1 tcp port 80 >/tmp/tcp.out 2>/tmp/tcp.err & p=\$!
until grep -q listening /tmp/tcp.err; do sleep 1; done
while kill -0 \$p 2>/dev/null; do nc -w 1 10.0.2.2 80 </dev/null >/dev/null 2>&1; done; wait \$p
cat /tmp/tcp.out; echo TCPERR; cat /tmp/tcp.err; echo TCP""-DONE
?^TCP-DONE
tcpdump -i eth0 'not a filter' >/tmp/bad.out 2>/tmp/bad.err; echo bad status \$?; head -2 /tmp/bad.err
su user -c 'tcpdump -i eth0 -c 1' >/tmp/nr.out 2>/tmp/nr.err; echo nonroot status \$?; head -2 /tmp/nr.err
tcpdump -i eth0 -nn -c 2 -w /tmp/cap.pcap icmp >/tmp/w.out 2>/tmp/w.err & p=\$!
until grep -q listening /tmp/w.err; do sleep 1; done
while kill -0 \$p 2>/dev/null; do ping -c 1 10.0.2.2 >/dev/null; done; wait \$p
ls -l /tmp/cap.pcap
tcpdump -nn -r /tmp/cap.pcap 2>/tmp/r.err | head -4; echo read status \$?; head -2 /tmp/r.err
echo FIELDS""-BEGIN
tcpdump -nn -vv -r /tmp/fields.pcap 2>/tmp/fields.err
echo FIELDS""-END
echo ALL""-DONE
?^ALL-DONE
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console.raw >$O/console.log
L=$O/console.log; fail=0
check() { grep -q -- "$2" $L && echo "ok   $N: $1" || { echo "FAIL $N: $1 (no '$2')"; fail=1; }; }
check 'package installs' '^install status 0$'
check 'tcpdump 4.99.7' 'tcpdump version 4\.99\.7'
check 'libpcap 1.11.1' 'libpcap version 1\.11\.1'
check '-D lists eth0' 'eth0'
check 'interface libc calls' '^iftest status 0$'
check 'live ICMP capture' 'ICMP echo request'
check 'ICMP capture count' '2 packets captured'
check 'live UDP DNS filter' '\.53:'
check 'live TCP filter' 'Flags \[S\]'
check 'a bad filter is rejected' '^bad status 1$'
check 'capture is root-only' '^nonroot status 1$'
check '-w writes a savefile' 'cap\.pcap'
check '-r reads it back' 'ICMP echo request'
if ! python3 tests/tcpdump/fields.py check $O/fields.pcap $L; then fail=1; fi
[ $fail -eq 0 ] || tail -100 $L
[ $fail -eq 0 ] && rm -rf $O $D $D.new
exit $fail
