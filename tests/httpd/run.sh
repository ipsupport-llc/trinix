#!/bin/sh
# tests/httpd/run.sh - httpd's FastCGI client and the sysweb service,
# in a trinix guest. A small C responder (app.c, built here for the
# machine; the Tryton stack is covered by ty's webfw.ty and by sysweb
# itself) sits behind httpd's -F /app; sysweb runs as its rc service
# and httpd routes /sys to it. Every check waits on a marker, loops
# stay bounded.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=httpd; emu=""; bios=out/bios.trx; wait=600 ;;
riscv64) N=rv64httpd; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf; wait=1500 ;;
x86_64) N=x86httpd
    command -v qemu-system-x86_64 >/dev/null 2>&1 || { echo "x86httpd: not run (no qemu-system-x86_64)"; exit 0; } ;;
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p $O
case $M in
trivm) lib=out/os/lib; link=; ext=trx ;;
riscv64|x86_64) lib=out/$M/lib; link="-b 65536"; ext=elf ;;
esac
for helper in app usflood evclients load; do
    out/trc --target="$M" -I os/include -o "$O/$helper.tas" "tests/httpd/$helper.c" &&
        out/tas --target="$M" -o "$O/$helper.o" "$O/$helper.tas" &&
        out/tld --target="$M" $link -o "$O/$helper.$ext" "$lib/crt0.o" "$O/$helper.o" "$lib/libc.a" || exit 1
done
trap 'rm -f $D $D.new' EXIT INT TERM
MACHINE=$M sh os/mkdisk.sh $D > /dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs put $D $O/app.$ext /bin/testapp
out/tfs put $D $O/usflood.$ext /bin/usflood
out/tfs put $D $O/evclients.$ext /bin/evclients
out/tfs put $D $O/load.$ext /bin/load || exit 1
out/tfs put $D tests/httpd/scale.sh /etc/scale.sh || exit 1
if [ "$M" = x86_64 ]; then
    # QEMU's serial FIFO may lose typed bursts. Run from autologin.
    printf 'console   /sbin/login      xterm   on\n' > $O/ttys
    out/tfs put $D $O/ttys /etc/ttys || exit 1
    printf 'sh /etc/scale.sh auto\nshutdown 0\n' > $O/profile
    out/tfs put $D $O/profile /root/.profile || exit 1
    timeout 900 qemu-system-x86_64 -machine q35 -smp 2 -m 256 -kernel out/x86_64/kernel.elf \
        -drive file=$D,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,disable-legacy=on \
        -netdev user,id=n0 -device virtio-net-pci,netdev=n0,disable-legacy=on \
        -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none \
        </dev/null >$O/console.raw 2>&1
    rc=$?
    [ "$rc" -ne 124 ] || { echo "FAIL $N timeout"; exit 1; }
    tr -d '\r' < $O/console.raw > $O/console.log
    grep '^connections=' $O/console.log
    grep -qx SCALE-OK $O/console.log || { echo "FAIL $N (log $O/console.log)"; exit 1; }
    echo "ok   $N: persistent connections, worker replacement and shutdown"
    rm -rf $O
    exit 0
fi
# httpd (for /sys) and sysweb on, as a machine would run them
{ echo 'httpd_enable="YES"'
  echo 'sysweb_enable="YES"'
} > $O.rc.conf
out/tfs put $D $O.rc.conf /etc/rc.conf
rm -f $O.rc.conf
fail=0
check() {   # check LABEL TEXT: TEXT must appear in the output
    if grep -qF -- "$2" "$O/console.log"; then echo "ok   $1"
    else echo "FAIL $1: missing '$2'"; fail=1; fi
}
timeout $wait python3 -I tests/lib/drive.py -t 540 -- out/trivm $emu -n -d $D $bios > $O/console.raw 2>&1 <<'EOS'
mkdir /tmp/www; echo static-ok > /tmp/www/s.txt
usflood
?^USFLOOD2-OK
/bin/testapp &
httpd -f /dev/null -p 8080 -d /tmp/www -t 180 -F /app=unix:/tmp/testapp.sock &
for i in $(seq 1 200); do [ -S /tmp/testapp.sock ] && break; sleep 1; done; echo sockready
?^sockready$
printf 'GET /app/echo?q=hello+world HTTP/1.0\r\nCookie: sid=abc123\r\n\r\n' | nc -w 5 127.0.0.1 8080
?^method=GET path=/echo q=q=hello\+world sid=sid=abc123$
printf 'POST /app/form HTTP/1.0\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: 20\r\n\r\nwho=me&note=hi+there' | nc -w 5 127.0.0.1 8080
?^body=who=me&note=hi\+there$
printf 'GET /app/redir HTTP/1.0\r\n\r\n' | nc -w 5 127.0.0.1 8080
?^HTTP/1.0 303 See Other$
printf 'GET /app/miss HTTP/1.0\r\n\r\n' | nc -w 5 127.0.0.1 8080
?^HTTP/1.0 404 Not Found$
wget -q -O - http://127.0.0.1:8080/s.txt
?^static-ok$
seq 1 20000 > /tmp/www/big.txt; wget -q -O - http://127.0.0.1:8080/big.txt | wc -c
?^1[0-9][0-9][0-9][0-9][0-9]$
wget -q -O - http://127.0.0.1:8080/app/big | wc -c; cat /tmp/applog
?^70[0-9][0-9][0-9]$
(printf 'POST /app/len HTTP/1.0\r\nContent-Length: 1572864\r\n\r\n'; dd if=/dev/zero bs=65536 count=24 2>/dev/null) | nc -w 120 127.0.0.1 8080 | grep '^len='
?^len=1572864$
printf 'port 8092\nroot /tmp/www\nmax_body 100\nlisting no\nfastcgi /app unix:/tmp/testapp.sock\n' > /tmp/h.conf; httpd -f /tmp/h.conf & sleep 2; printf 'POST /app/len HTTP/1.0\r\nContent-Length: 200\r\n\r\n' | nc -w 5 127.0.0.1 8092 | head -1
?^HTTP/1.0 413
mkdir -p /tmp/www/sub; printf 'GET /sub/ HTTP/1.0\r\n\r\n' | nc -w 5 127.0.0.1 8092 | head -1
?^HTTP/1.0 403
printf 'bogus 1\n' > /tmp/bad.conf; httpd -f /tmp/bad.conf; echo "BADCONF $?"
?^BADCONF 2$
mkdir /tmp/alpha /tmp/beta
echo alpha-site > /tmp/alpha/home.html
echo beta-site > /tmp/beta/welcome.html
echo default-site > /tmp/www/home.html
printf 'port 8093\nroot /tmp/www\nindex home.html\nlisting no\nhost alpha.example alpha-alias.example\nroot /tmp/alpha\nfastcgi /app unix:/tmp/testapp.sock\nhost beta.example\nroot /tmp/beta\nindex welcome.html\n' > /tmp/vhosts.conf
httpd -f /tmp/vhosts.conf &
for i in $(seq 1 300); do netstat | grep -q '[*]:8093 .*LISTEN' && { echo VHOST""-READY; break; }; done
?^VHOST-READY$
vget() { printf '%b' "$1" | nc -w 5 127.0.0.1 8093 | tr -d '\r' | tail -1; }
vget 'GET / HTTP/1.1\r\nHost: AlPhA.Example\r\nConnection: close\r\n\r\n'
?^alpha-site$
vget 'GET / HTTP/1.1\r\nhost: aLpHa-AlIaS.Example:8093\r\nConnection: close\r\n\r\n'
?^alpha-site$
vget 'GET / HTTP/1.1\nHost: BeTa.Example\nConnection: close\n\n'
?^beta-site$
vget 'GET / HTTP/1.1\r\nHost: bEtA.Example:8093\r\nConnection: close\r\n\r\n'
?^beta-site$
vget 'GET / HTTP/1.1\r\nHost: unknown.example\r\nConnection: close\r\n\r\n'
?^default-site$
vget 'GET / HTTP/1.0\r\n\r\n'
?^default-site$
vget 'GET /app/echo?q=host HTTP/1.1\r\nHost: Alpha.Example:8093\r\nConnection: close\r\n\r\n'
?^method=GET path=/echo q=q=host sid=$
vget 'GET /app/echo HTTP/1.1\r\nHost: Beta.Example\r\nConnection: close\r\n\r\n'
?^404 Not Found$
mkdir /tmp/alpha/sub; vget 'GET /sub/ HTTP/1.1\r\nHost: Alpha.Example\r\n\r\n'
?^403 Forbidden$
kill %%
printf 'host alpha.example\nport 8093\n' > /tmp/badvhost.conf; httpd -f /tmp/badvhost.conf; echo "HOSTGLOBAL $?"
?^httpd: /tmp/badvhost\.conf:2: .*port$
?^HOSTGLOBAL 2$
{ echo 'port 8093'; for i in $(seq 1 40); do printf 'host site%s.example\nroot /tmp/beta\nindex welcome.html\nfastcgi /f%s unix:/tmp/none%s.sock\n' $i $i $i; done; } > /tmp/manyhosts.conf
httpd -f /tmp/manyhosts.conf &
for i in $(seq 1 300); do netstat | grep -q '[*]:8093 .*LISTEN' && { echo MANY""-READY; break; }; done
?^MANY-READY$
vget 'GET / HTTP/1.1\r\nHost: site40.example\r\nConnection: close\r\n\r\n'
?^beta-site$
kill %%
mv /etc/httpd.conf /tmp/etc-httpd.conf; httpd -p 8094 -d /tmp/www & fallback_pid=$!
for i in $(seq 1 300); do netstat | grep -q '[*]:8094 .*LISTEN' && break; done
wget -q -O /tmp/fallback.txt http://127.0.0.1:8094/s.txt
sed -n 's/^Uid:[[:space:]]*/UID /p' /proc/$fallback_pid/status
?^UID +80
cat /tmp/fallback.txt
?^static-ok$
kill $fallback_pid; mv /tmp/etc-httpd.conf /etc/httpd.conf
ls /usr/etc/httpd.conf /usr/share/doc/examples/httpd.conf /usr/share/doc/reference/TRYTON-WEB.md | wc -l | sed 's/^ */FILES /'
?^FILES 3$
printf 'POST /s.txt HTTP/1.0\r\nContent-Length: 3\r\n\r\nabc' | nc -w 5 127.0.0.1 8080
?^HTTP/1.0 501 Not Implemented$
printf 'port 8095\nroot /tmp/www\nmax_connections 51\nkeepalive_timeout 30\nfastcgi /app unix:/tmp/testapp.sock\n' > /tmp/event.conf
printf 'port 8096\nroot /tmp/www\nkeepalive_timeout 1\n' > /tmp/idle.conf
httpd -f /tmp/event.conf &
httpd -f /tmp/idle.conf &
httpd -f /dev/null -p 8081 -d /tmp/www -t 2 -F /app=unix:/tmp/testapp.sock &
for port in 8095 8096 8081; do
    for i in $(seq 1 300); do netstat | grep -q "[*]:$port .*LISTEN" && break; done
done
evclients
?^EVCLIENTS-OK$
kill %1; sleep 1
printf 'GET /app/echo HTTP/1.0\r\n\r\n' | nc -w 5 127.0.0.1 8080
?^HTTP/1.0 502 Bad Gateway$
for i in $(seq 1 200); do [ -S /var/run/sysweb.sock ] && break; sleep 1; done; echo swready
?^swready$
wget -q -O /tmp/sys.html http://127.0.0.1/sys; grep -q 'trinix' /tmp/sys.html && echo SYS""PAGE
?^SYSPAGE$
wget -q -O /tmp/api.json http://127.0.0.1/sys/api/system; grep -q "\"hostname\":\"$(cat /etc/hostname)\"" /tmp/api.json && echo SYS""HOST
?^SYSHOST$
wget -q -O - http://127.0.0.1/sys/api/procs | grep -q 'sysweb' && echo SYS""PROCS
?^SYSPROCS$
wget -q -O - http://127.0.0.1/sys/api/disks | grep -q '"/"' && echo SYS""DISKS
?^SYSDISKS$
sh /etc/scale.sh || echo SCALE""-FAIL
?^SCALE-(OK|FAIL)$
shutdown 0
EOS
rc=$?
tr -d '\r' < $O/console.raw | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console.log
[ $rc -eq 0 ] || { echo "FAIL $N: the guest script did not finish (log $O/console.log)"; fail=1; }
check "scale finished" SCALE-OK
[ $fail -eq 0 ] && echo "ok   $N: virtual hosts, aliases, default fallback, per-site FastCGI and config errors"
[ $fail -eq 0 ] && echo "ok   $N: FastCGI through httpd (GET with a query, POST, cookies, a redirect, 404, 501, 502, 504, a 70 KB reply, a 1.5 MB upload streamed), httpd.conf (max_body 413, listing off 403, a bad line refused, the base's defaults when /etc has none), static files, sysweb's page and API"
[ $fail -eq 0 ] && echo "ok   $N: 50 persistent clients, a stalled head, the connection cap, idle close, pipelining and a slow FastCGI responder"
grep 'connections=.*requests/s=' $O/console.log
[ $fail -eq 0 ] && echo "ok   $N: persistent connections, worker replacement and shutdown"
[ $fail -eq 0 ] && rm -rf $O
exit $fail
