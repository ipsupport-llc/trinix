#!/bin/sh
# Compare the two Dropbear KEMs against the same source built by the host.
# Run after building toolchain, buildkernel and buildworld for the target.
set -eu
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) OS=out/os; X=trx; bios=out/bios.trx; emu=; base= ;;
riscv64) OS=out/riscv64; X=elf; bios=$OS/bios.elf
    emu="-m rv64 --no-host-calls"; base="-b 65536" ;;
*) exit 2 ;;
esac
W=$(mktemp -d "$PWD/out/test-pqkat-$M.XXXXXXXX")
trap 'rc=$?; if [ "$rc" -eq 0 ]; then rm -rf "$W"; else echo "pqkat logs: $W"; fi' EXIT
D=$W/test.img
S=ports/dropbear/src
C=ports/crypto/libtomcrypt/src
# On glibc the endian macros are already visible through sys/types.h.
case $(uname -s) in
Darwin) hostopts="-DHAVE_STRLCPY -DHAVE_STRLCAT -DHAVE_STATIC_ASSERT" ;;
Linux) hostopts="-DHAVE_DECL_HTOLE64 -DHAVE_ENDIAN_H -DHAVE_STATIC_ASSERT" ;;
*) hostopts="-DHAVE_STATIC_ASSERT" ;;
esac
${CC:-cc} -O2 $hostopts -I "$S" -I ports/crypto/dropbear -I ports/crypto/libtommath \
    -I "$C/headers" -DDROPBEAR_CLIENT -DDROPBEAR_SERVER tests/ssh/pqkat.c \
    "$S/mlkem768.c" "$S/sntrup761.c" "$C/hashes/sha2/sha512.c" \
    "$C/misc/crypt/crypt_argchk.c" -o "$W/host"
out/trc --target="$M" -I os/include -I "$S" -o "$W/pqkat.tas" tests/ssh/pqkat.c
out/tas --target="$M" -o "$W/pqkat.o" "$W/pqkat.tas"
out/tld --target="$M" $base -o "$W/pqkat.$X" "$OS/lib/crt0.o" "$W/pqkat.o" \
    "$OS/ports/dropbear/libport.a" "$OS/ports/crypto/libport.a" "$OS/lib/libc.a"

MACHINE=$M sh os/mkdisk.sh "$D" >/dev/null
out/tfs put "$D" tests/lib/autologin /etc/autologin
out/tfs put "$D" "$W/pqkat.$X" /tmp/pqkat
out/tfs chmod "$D" 755 /tmp/pqkat
timeout 300 python3 -I tests/lib/drive.py -t 270 -- out/trivm $emu -n -d "$D" "$bios" \
    >"$W/console" 2>&1 <<'EOS'
/tmp/pqkat mlkem768 /tmp/mlkem768 ; echo mlkem768 status:$?
?^mlkem768 status:[0-9]+$
/tmp/pqkat sntrup761 /tmp/sntrup761 ; echo sntrup761 status:$?
?^sntrup761 status:[0-9]+$
shutdown 0
EOS

fail=0
for kem in mlkem768 sntrup761; do
    "$W/host" "$kem" "$W/$kem.want" >"$W/$kem.host"
    grep "^$kem keypair " "$W/console" || :
    if out/tfs getb "$D" "/tmp/$kem" "$W/$kem.got" &&
        cmp "$W/$kem.want" "$W/$kem.got" &&
        grep -q "^$kem status:0$" "$W/console"; then
        echo "ok   $M $kem (keys, ciphertext, shared secret and rejection match the host)"
    else
        echo "FAIL $M $kem"
        fail=1
    fi
done
exit "$fail"
