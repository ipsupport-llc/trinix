#!/bin/sh
# tests/ty/net.sh - Tryton's socket, select and urllib.request modules
# (docs/TRYTON.md): each tests/ty/net/*.ty runs under the host's python3
# and inside trinix (trivm -n), and must print the same and exit the same.
# NAME.args has the program's arguments; @BASE@ there is the URL of an
# HTTP server on the host (tests/ty/net/server.py): http://127.0.0.1:PORT
# for python3, http://10.0.2.2:PORT (the emulator's gateway) in trinix;
# @HOST@ is that host, @LPORT@ the port of its line server, @TLSA@ and
# @TLSB@ the ports of its TLS servers, @CA@ the test CA's certificate
# (tests/ty/net/pki.sh makes them; without an OpenSSL that can, the TLS
# programs are skipped). TY_PART=normal runs the programs, =stress
# them collecting at every allocation, each in a boot of its own; unset,
# both in one boot. The stress half is two boots: stress has the slow
# ones (STRESS1), stress2 every other program, new ones included.
cd "$(dirname "$0")/../.."
PART=${TY_PART:-all}
case $PART in
all|normal) N=tynet ;;
stress) N=tynetgc ;;
stress2) N=tynetgc2 ;;
*) echo "FAIL tynet: TY_PART is all, normal, stress or stress2"; exit 2 ;;
esac
normal() { case $PART in all|normal) return 0 ;; esac; return 1; }
stressed() { case $PART in all|stress|stress2) return 0 ;; esac; return 1; }
O=out/test-$N
D=$O/disk.img
rm -rf $O
mkdir -p $O
skip=
sh tests/ty/net/pki.sh $O/pki > $O/pki.log 2>&1 || skip=tls
python3 -I tests/ty/net/server.py $O &
srv=$!
trap 'kill $srv 2>/dev/null; wait $srv 2>/dev/null; rm -f $D' EXIT INT TERM
i=0
while [ ! -s $O/port ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
[ -s $O/port ] || { echo "FAIL tynet: the host's HTTP server did not start"; exit 1; }
read port lport tlsa tlsb tlsc tlsd tlse < $O/port
fail=0
TESTS=${TY_TESTS:-$(cd tests/ty/net && ls *.ty | sed "s/\.ty$//")}   # TY_TESTS="a b": only those
STRESS1="tls fromimport lines"
case $PART in
stress) TESTS=$STRESS1 ;;
stress2) TESTS=$(for n in $TESTS; do case " $STRESS1 " in (*" $n "*) ;; (*) echo $n ;; esac; done) ;;
esac
[ -n "$skip" ] && { TESTS=$(echo $TESTS | tr ' ' '\n' | grep -v '^tls$'); echo "skip tynet tls: no OpenSSL with -not_before (see $O/pki.log)"; }
args() {   # args NAME HOST CA
    [ -f tests/ty/net/$1.args ] && sed "s|@BASE@|http://$2:$port|g; s|@HOST@|$2|g; s|@LPORT@|$lport|g; s|@TLSA@|$tlsa|g; s|@TLSB@|$tlsb|g; s|@CA@|$3|g" tests/ty/net/$1.args
}
for n in $TESTS; do
    a=$(args $n 127.0.0.1 $PWD/$O/pki/ca.pem)
    (cd tests/ty/net && timeout 60 python3 -I ../pyrun.py $n.ty $a) > $O/$n.want 2> $O/$n.pyerr
    echo $? > $O/$n.wantrc
done

sh os/mkdisk.sh $D > /dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs mkdir $D /t
{
    echo "cd /t"
    normal && for n in $TESTS; do echo "ty $n.ty $(args $n 10.0.2.2 /t/ca.pem) > $n.out; echo \$? > $n.rc"; done
    # again with a collection before every allocation (os/lib/tygc.c)
    stressed && for n in $TESTS; do echo "TY_GCSTRESS=1 ty $n.ty $(args $n 10.0.2.2 /t/ca.pem) > $n.sout; echo \$? > $n.src"; done
    if normal; then
        # the TLS library's known answers and handshake times (tlsget)
        # and the forged issuer (7: the signature) and the expired certificate (10)
        # and TLS_AES_256_GCM_SHA384 (SHA-384 in the key schedule)
        [ -z "$skip" ] && echo "{ tlsget -t; tlsget -c ca.pem 10.0.2.2 $tlsa; tlsget -c ca.pem -n tls.test 10.0.2.2 $tlsb; tlsget -c ca.pem 10.0.2.2 $tlsc; tlsget -c ca.pem 10.0.2.2 $tlsd; tlsget -c ca.pem 10.0.2.2 $tlse; } > tlsget.out 2>&1"
        # wget (ports/tls/wget.c): a redirect over http; https with the test
        # CA, refused without it, -k, and a redirect over https
        echo "wget -q -O - http://10.0.2.2:$port/sub > wget.out 2>&1"
        [ -z "$skip" ] && echo "{ wget -q --ca-certificate=ca.pem -O big-tls.txt https://10.0.2.2:$tlsa/big.txt; echo get=\$?; wget -q -O - https://10.0.2.2:$tlsa/hello.txt; echo nocheck=\$?; wget -q -k -O - https://10.0.2.2:$tlsa/sub; } >> wget.out 2>&1"
    fi
    echo "echo tynet-tests-done"
} > $O/guest.sh
out/tfs put $D $O/guest.sh /t/run.sh
for n in $TESTS; do out/tfs put $D tests/ty/net/$n.ty /t/$n.ty; done
[ -f $O/pki/ca.pem ] && out/tfs put $D $O/pki/ca.pem /t/ca.pem
timeout -k 10 600 out/trivm -q -n -d $D out/bios.trx > $O/console.log 2>&1 <<'EOS'
sh /t/run.sh
shutdown 0
EOS
grep -q '^tynet-tests-done' $O/console.log || { echo "FAIL tynet: the guest script did not finish (see $O/console.log)"; fail=1; }

pass=0
normal && for n in $TESTS; do
    out/tfs cat $D /t/$n.out > $O/$n.got 2> /dev/null
    rc=$(out/tfs cat $D /t/$n.rc 2> /dev/null)
    want=$(cat $O/$n.wantrc)
    if [ "$rc" != "$want" ] || ! cmp -s $O/$n.got $O/$n.want; then
        echo "FAIL $n (exit $rc, python $want)"
        diff $O/$n.got $O/$n.want | head -10
        fail=1
    else
        pass=$((pass + 1))
    fi
done
spass=0
stressed && for n in $TESTS; do
    out/tfs cat $D /t/$n.sout > $O/$n.sgot 2> /dev/null
    rc=$(out/tfs cat $D /t/$n.src 2> /dev/null)
    want=$(cat $O/$n.wantrc)
    if [ "$rc" != "$want" ] || ! cmp -s $O/$n.sgot $O/$n.want; then
        echo "FAIL $n under TY_GCSTRESS=1 (exit $rc, python $want)"
        diff $O/$n.sgot $O/$n.want | head -10
        fail=1
    else
        spass=$((spass + 1))
    fi
done
if normal && [ -z "$skip" ]; then
    out/tfs cat $D /t/tlsget.out > $O/tlsget.out 2> /dev/null
    if ! grep -q '^kat ok' $O/tlsget.out || [ $(grep -c ', handshake ' $O/tlsget.out) -ne 3 ] ||
       ! grep -q '^TLS_AES_256_GCM_SHA384, handshake ' $O/tlsget.out ||
       ! grep -q 'certificate signature failure (code 7)' $O/tlsget.out || ! grep -q 'certificate has expired (code 10)' $O/tlsget.out; then
        echo "FAIL tlsget (see $O/tlsget.out)"; cat $O/tlsget.out; fail=1
    fi
fi
if normal; then
    out/tfs cat $D /t/wget.out > $O/wget.out 2> /dev/null
    want=2; [ -n "$skip" ] && want=1
    if [ "$(grep -c '^the index of sub/, after a redirect' $O/wget.out)" != $want ]; then
        echo "FAIL wget redirects (see $O/wget.out)"; cat $O/wget.out; fail=1
    elif [ -z "$skip" ]; then
        out/tfs cat $D /t/big-tls.txt > $O/big-tls.txt 2> /dev/null
        if ! grep -q '^get=0' $O/wget.out || ! cmp -s $O/big-tls.txt $O/www/big.txt || ! grep -q '^nocheck=1' $O/wget.out ||
           ! grep -q 'the certificate is not valid' $O/wget.out; then
            echo "FAIL wget https (see $O/wget.out)"; cat $O/wget.out; fail=1
        fi
    fi
fi
[ $fail -eq 0 ] && normal && [ -z "$skip" ] && grep ', handshake ' $O/tlsget.out | sed 's/^/     tlsget: /'
if [ $fail -eq 0 ]; then
    case $PART in
    normal) echo "ok   tynet ($pass programs with sockets, select, urlopen and ssl print what CPython prints; TLS known answers; wget over http and https)" ;;
    stress|stress2) echo "ok   $N ($spass programs collecting at every allocation print what CPython prints)" ;;
    *) echo "ok   tynet ($pass programs with sockets, select, urlopen and ssl print what CPython prints, also when collecting at every allocation; TLS known answers; wget over http and https)" ;;
    esac
fi
exit $fail
