#!/bin/sh
# tests/arch/tern.sh - the ternary libc code on a binary machine, here
# the host (docs/ARCH.md step C3). The host's cc builds <tern.h>'s plain
# C (no __trivm__) with os/lib/tnn.c, tlm.c, tlmtok.c and crypt.c, our headers
# after the host's (-idirafter), and checks:
#   - every t_* against a digit-by-digit model of the word;
#   - libtnn on the digits test set: every logit equal to the
#     reference's in nn/digits-test.txt (the nn suite's, on trivm);
#   - the C twins of tlm_s.tas against the definition;
#   - crypt(3)'s SHA-512 on emulated trits against the host's hashlib
#     (tests/lib/sha512crypt.py, itself checked by Drepper's examples).
cd "$(dirname "$0")/../.."
O=out/tern
mkdir -p $O
if ! ${CC:-cc} -O2 -std=gnu11 -idirafter os/include -o $O/terntest tests/arch/terntest.c \
        tests/arch/terncrypt.c os/lib/tnn.c os/lib/tlm.c os/lib/tlmtok.c > $O/cc.log 2>&1; then
    cat $O/cc.log
    echo "FAIL tern: the host's cc failed"
    exit 1
fi
fail=0
$O/terntest ops > $O/out 2>&1 || fail=1
$O/terntest digits nn/digits.tnn nn/digits-test.txt >> $O/out 2>&1 || fail=1
$O/terntest tlm >> $O/out 2>&1 || fail=1
crypt() {    # crypt KEY SETTING WANT
    got=$($O/terntest crypt "$1" "$2")
    if [ "$got" = "$3" ]; then echo "ok crypt $2" >> $O/out
    else echo "FAIL crypt '$1' '$2': $got, want $3" >> $O/out; fail=1; fi
}
# 1000 rounds, the least (the default 5000 take some 9 s here)
python3 -I tests/lib/sha512crypt.py --selftest > /dev/null || fail=1
k1="Hello world!"
k2="a key longer than one SHA-512 block, so that crypt's loops over the key take more than one step"
crypt "$k1" '$6$rounds=1000$saltstring' "$(python3 -I tests/lib/sha512crypt.py "$k1" saltstring 1000)"
crypt "$k2" '$6$rounds=1000$tern.sh' "$(python3 -I tests/lib/sha512crypt.py "$k2" tern.sh 1000)"
if [ $fail -eq 0 ]; then
    echo "ok   tern (tern.h's C on the host: $(sed -n 's/^ok tern ops: //p' $O/out); digits logits $(sed -n 's/.*reference.s: //p' $O/out); tlm kernels; crypt \$6\$)"
else
    cat $O/out
    echo "FAIL tern"
fi
exit $fail
