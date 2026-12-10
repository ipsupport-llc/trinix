#!/bin/sh
# Set and query the clock on either machine, with an optional socket-free run.
set -eu
cd "$(dirname "$0")/../.."
M=${1:-trivm}
O=out/test-ntp-$M
mkdir -p "$O"
case $M in
trivm) bios=out/bios.trx; lib=out/os/lib; link=; flags= ;;
riscv64) bios=out/riscv64/bios.elf; lib=out/riscv64/lib; link="-b 65536"; flags="-m rv64 --no-host-calls" ;;
*) exit 2 ;;
esac
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -I os/bin/ntpdate \
    tests/ntp/packet.c os/bin/ntpdate/sntp.c -o "$O/packet"
"$O/packet"
for src in tests/ntp/clock.c tests/ntp/packet.c os/bin/ntpdate/sntp.c; do
    name=$(basename "$src" .c)
    out/trc --target="$M" -I os/include -I os/bin/ntpdate -o "$O/$name.tas" "$src"
    out/tas --target="$M" -o "$O/$name.o" "$O/$name.tas"
done
out/tld --target="$M" $link -o "$O/clock" "$lib/crt0.o" "$O/clock.o" "$lib/libc.a"
out/tld --target="$M" $link -o "$O/guest-packet" "$lib/crt0.o" "$O/packet.o" "$O/sntp.o" "$lib/libc.a"

D=$O/disk.img
trap 'rm -f "$D" "$D.new"' EXIT
MACHINE=$M sh os/mkdisk.sh "$D" > "$O/disk.log" 2>&1 || { cat "$O/disk.log"; exit 1; }
out/tfs put "$D" tests/lib/autologin /etc/autologin
# ntpdate's records go to the kernel log while syslogd is off
printf '%s\n' 'syslogd_enable="NO"' > "$O/rc.conf"
out/tfs put "$D" "$O/rc.conf" /etc/rc.conf
out/tfs put "$D" "$O/clock" /bin/clocktest
out/tfs put "$D" "$O/guest-packet" /bin/packettest

if ! timeout 900 python3 -I tests/lib/drive.py -t 300 -- out/trivm $flags -q -d "$D" "$bios" \
    > "$O/clock.log" 2>&1 <<'EOS'
/bin/packettest
?^ok +SNTP encoding, validation, signed offset and era rollover$
/bin/clocktest
?^CLOCK-OK$
cat /proc/sys/kernel/wallclock
?^1$
service ntpdate enabled; echo "NTPSVC-$?"
?^NTPSVC-1$
date 022912002024 && date '+SET-%F'
?^SET-2024-02-29$
date 022912002023; echo "BAD-DATE-$?"
?^BAD-DATE-1$
su user -c 'date 010100002030'; echo "USER-DATE-$?"
?^USER-DATE-1$
date '+STILL-%F'
?^STILL-2024-02-29$
date -s '2030-01-02 03:04:05' && date '+ISO-%F-%H:%M'
?^ISO-2030-01-02-03:04$
/bin/time ntpdate -q -p 49123 localhost; echo "LOOPBACK-TIMEOUT-$?"
?^ntpdate: localhost: no usable reply:
?^real [1-9][.][0-9]+$
?^LOOPBACK-TIMEOUT-1$
shutdown 0
EOS
then
    cat "$O/clock.log"
    exit 1
fi
echo "ok   $M clock APIs, date, emulator service default and loopback timeout"
if [ "${NTP_LOCAL_ONLY:-0}" = 1 ]; then exit 0; fi

if ! timeout 180 python3 -I tests/ntp/server.py out/trivm $flags -q -n -d "$D" "$bios" \
    > "$O/network.log" 2>&1; then
    cat "$O/network.log"
    exit 1
fi
echo "ok   $M SNTP query, step, permissions, service log and reply timeout"
