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
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p $O
case $M in
trivm) lib=out/os/lib; link=; ext=trx ;;
riscv64) lib=out/riscv64/lib; link="-b 65536"; ext=elf ;;
esac
out/trc --target="$M" -I os/include -o "$O/app.tas" tests/httpd/app.c &&
    out/tas --target="$M" -o "$O/app.o" "$O/app.tas" &&
    out/tld --target="$M" $link -o "$O/app.$ext" "$lib/crt0.o" "$O/app.o" "$lib/libc.a" &&
    out/trc --target="$M" -I os/include -o "$O/usflood.tas" tests/httpd/usflood.c &&
    out/tas --target="$M" -o "$O/usflood.o" "$O/usflood.tas" &&
    out/tld --target="$M" $link -o "$O/usflood.$ext" "$lib/crt0.o" "$O/usflood.o" "$lib/libc.a" || exit 1
trap 'rm -f $D $D.new' EXIT INT TERM
MACHINE=$M sh os/mkdisk.sh $D > /dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs put $D $O/app.$ext /bin/testapp
out/tfs put $D $O/usflood.$ext /bin/usflood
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
timeout $wait python3 -I tests/lib/drive.py -t 300 -- out/trivm $emu -n -d $D $bios > $O/console.raw 2>&1 <<'EOS'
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
mv /etc/httpd.conf /tmp/etc-httpd.conf; httpd -p 8094 -d /tmp/www & sleep 2; ps -ax | grep -v grep | grep 'httpd -p 8094' | head -1 | awk '{print "UID", $3}'; wget -q -O - http://127.0.0.1:8094/s.txt; kill %%; mv /tmp/etc-httpd.conf /etc/httpd.conf; ls /usr/etc/httpd.conf /usr/share/doc/examples/httpd.conf /usr/share/doc/reference/TRYTON-WEB.md | wc -l | sed 's/^ */FILES /'
?^UID +80
?^static-ok$
?^FILES 3$
printf 'POST /s.txt HTTP/1.0\r\nContent-Length: 3\r\n\r\nabc' | nc -w 5 127.0.0.1 8080
?^HTTP/1.0 501 Not Implemented$
httpd -f /dev/null -p 8081 -d /tmp/www -t 2 -F /app=unix:/tmp/testapp.sock &
sleep 1
printf 'GET /app/slow HTTP/1.0\r\n\r\n' | nc -w 30 127.0.0.1 8081
?^HTTP/1.0 504 Gateway Timeout$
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
shutdown 0
EOS
rc=$?
tr -d '\r' < $O/console.raw | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console.log
[ $rc -eq 0 ] || { echo "FAIL $N: the guest script did not finish (log $O/console.log)"; fail=1; }
[ $fail -eq 0 ] && echo "ok   $N: FastCGI through httpd (GET with a query, POST, cookies, a redirect, 404, 501, 502, 504, a 70 KB reply, a 1.5 MB upload streamed), httpd.conf (max_body 413, listing off 403, a bad line refused, the base's defaults when /etc has none), static files, sysweb's page and API"
[ $fail -eq 0 ] && rm -rf $O
exit $fail
