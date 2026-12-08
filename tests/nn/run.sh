#!/bin/sh
# tests/nn/run.sh - the ternary digits network (nn/) inside trinix: libtnn
# with TDOT must reproduce every logit the host computed, exactly.
cd "$(dirname "$0")/../.."
fail=0
D=out/test-nn.img
sh os/mkdisk.sh $D >/dev/null
out/tfs put $D tests/lib/autologin /etc/autologin
got=$(timeout -k 10 300 out/trivm -d $D out/bios.trx 2>&1 <<'EOS'
tnn /var/db/nn/digits.tnn /var/db/nn/digits-test.txt
tnn /var/db/nn/digits.tnn /var/db/nn/digits-test.txt -show 3
shutdown 0
EOS
)
plain=$(printf '%s\n' "$got" | sed -E 's/^[^ ]*[$#] //')
for w in "logits equal to the host's: 200/200" "digits-mlp-ternary: 200 images, accuracy 97.5% (195 right)" \
         "image 3: label 5, trinix says 5 (host: 5)"; do
    printf '%s\n' "$plain" | grep -qxF -- "$w" || { echo "FAIL nn: missing '$w'"; fail=1; }
done
[ $fail -eq 0 ] && echo "ok   nn (ternary digits MLP: 97.5% on 200 generated images, every logit equals the host's)"
[ $fail -eq 0 ] || printf '%s\n' "$got" | tail -20
exit $fail
