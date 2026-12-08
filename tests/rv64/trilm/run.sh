#!/bin/sh
# tests/rv64/trilm/run.sh - suite rv64trilm: TriLM 99M (nn/trilm) in
# trinix on riscv64. The model file is the one `make trilm` writes on
# the host, stored as its bytes (BCT words) on the binary TFS by
# install.sh; the loader decodes them (<tnn.h>) and libtnn computes
# through <tern.h>, so every token and logit must equal CPython's
# (nn/trilm/tlm.py through tests/ty/tnn.py), as suite trilm checks on
# trivm. The prompts and token counts are small: a binary hart has no
# TDOT, and the bench lines report what that costs. Then on 4 harts
# (through the firmware, out/riscv64/bios.elf) with the products on 4
# threads: the same tokens, and the tokens per second. Skipped when
# the model is not converted (`make trilm`).
cd "$(dirname "$0")/../../.."
TLM=out/trilm/trilm99m.tlm
PY=out/trilm/venv/bin/python
if [ ! -f $TLM ] || [ ! -x $PY ]; then
    echo "ok   rv64trilm (skipped: no model (run make trilm))"
    exit 0
fi
K=out/riscv64/kernel.elf
FW=out/riscv64/bios.elf
[ -f $K ] && [ -f $FW ] || { echo "FAIL rv64trilm: no riscv64 build (make buildkernel buildworld TARGET=riscv64)"; exit 1; }
O=out/test-rv64trilm
D=out/test-rv64trilm.img
rm -rf $O
mkdir -p $O/a $O/b $O/c $O/d
trap 'rm -f $D $D.new' EXIT INT TERM
fail=0
printf '#n=4\n#temp=0\n#trace=1\nThe capital of France is\n' > $O/a/prompt.txt
printf '#n=3\n#temp=800\n#seed=7\n#trace=1\nOnce upon a time\n' > $O/b/prompt.txt
printf '#n=2\n#temp=0\n#trace=1\n' > $O/d/prompt.txt
# the tokenizer's corners, as suite trilm: accents (UTF-8 in the file,
# code points to the tokenizer), a tab, a contraction, digits,
# <|endoftext|>, a second line
printf '#n=2\n#temp=0\n#trace=1\nCaf\303\251  na\303\257ve\tit'"'"'s 1958:<|endoftext|>x\n  y\n' > $O/c/prompt.txt
for r in a b c d; do
    (cd $O/$r && timeout 300 ../../../$PY -I ../../../tests/ty/pyrun.py ../../../nn/trilm/trilm.ty < prompt.txt) \
        > $O/$r.want 2> $O/$r.pyerr || { echo "FAIL rv64trilm: CPython ($r)"; cat $O/$r.pyerr; fail=1; }
done

# an image with room for the model (install.sh puts it in, bytes as
# they are on the binary TFS: its size there is the host file's)
MACHINE=riscv64 TRINIX_DISK_BLOCKS=$(( $(wc -c < $TLM) / 4096 + 70000 )) sh os/mkdisk.sh $D > $O/mkdisk.log || exit 1
out/tfs ls $D /var/db/nn | grep -q " $(wc -c < $TLM | tr -d ' ')  trilm99m.tlm$" ||
    { echo "FAIL rv64trilm: the model is not in the image with the host file's size"; out/tfs ls $D /var/db/nn; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
for d in /t /t/a /t/b /t/c /t/d; do out/tfs mkdir $D $d; done
for r in a b c d; do out/tfs put $D $O/$r/prompt.txt /t/$r/prompt.txt; done
cat > $O/guest.sh <<'EOF'
ty -c /usr/share/nn/trilm.ty -o /t/trilm
cd /t/a && TRILM_THREADS=1 /t/trilm < prompt.txt > out; echo $? > rc
cd /t/b && TRILM_THREADS=1 /t/trilm < prompt.txt > out; echo $? > rc
cd /t/c && TRILM_THREADS=1 /t/trilm < prompt.txt > out; echo $? > rc
cd /t/d && TRILM_THREADS=1 /t/trilm < prompt.txt > out; echo $? > rc
TRILM_THREADS=1 trilm -b -n 2 The capital of France is > /t/bench.out
echo rv64trilm-tests-done
EOF
out/tfs put $D $O/guest.sh /t/run.sh
timeout -k 10 1800 out/trivm -m rv64 --no-host-calls --ram 512 -d $D $K > $O/console.log 2>&1 <<'EOS'
sh /t/run.sh
shutdown 0
EOS
grep -q '^rv64trilm-tests-done' $O/console.log || { echo "FAIL rv64trilm: the guest script did not finish (see $O/console.log)"; fail=1; }
for r in a b c d; do
    out/tfs getb $D /t/$r/out $O/$r.got 2> /dev/null
    rc=$(out/tfs cat $D /t/$r/rc 2> /dev/null)
    if [ "$rc" != 0 ] || ! cmp -s $O/$r.got $O/$r.want; then
        echo "FAIL rv64trilm ($r: exit $rc)"
        diff $O/$r.got $O/$r.want | head -10
        fail=1
    fi
done
# on 4 harts through the firmware: 4 threads give the same tokens
cat > $O/guest4.sh <<'EOF'
cd /t/a && /t/trilm < prompt.txt > out4; echo $? > rc4
trilm -b -n 2 The capital of France is > /t/bench4.out
echo rv64trilm-smp-done
EOF
out/tfs put $D $O/guest4.sh /t/run4.sh
timeout -k 10 1800 out/trivm -m rv64 --no-host-calls --ram 512 -c 4 -d $D $FW > $O/console4.log 2>&1 <<'EOS'
sh /t/run4.sh
shutdown 0
EOS
grep -q '^rv64trilm-smp-done' $O/console4.log || { echo "FAIL rv64trilm: the 4-hart script did not finish (see $O/console4.log)"; fail=1; }
out/tfs getb $D /t/a/out4 $O/a.got4 2> /dev/null
cmp -s $O/a.got4 $O/a.want || { echo "FAIL rv64trilm (a, 4 harts, 4 threads)"; diff $O/a.got4 $O/a.want | head -5; fail=1; }
tps() { sed -n 's/.*tokens in [0-9]* ms: \([0-9.]*\) tokens\/s.*/\1/p' $1; }
out/tfs getb $D /t/bench.out $O/bench.out 2> /dev/null
out/tfs getb $D /t/bench4.out $O/bench4.out 2> /dev/null
[ $fail -eq 0 ] && echo "ok   rv64trilm (TriLM 99M on riscv64: 11 tokens and logits from 4 prompts equal CPython's; $(tps $O/bench.out) tokens/s on 1 hart/thread, $(tps $O/bench4.out) on 4)"
exit $fail
