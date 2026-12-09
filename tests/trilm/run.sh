#!/bin/sh
# tests/trilm/run.sh - TriLM 99M (nn/trilm) inside trinix. The Tryton
# program nn/trilm/trilm.ty writes text for four prompts on stdin
# (greedy, sampled with a seed, the tokenizer's corners, and none: its
# example); every token and its logit must equal what CPython prints when it
# runs the same program with the host's reference (nn/trilm/tlm.py,
# through tests/ty/tnn.py). Also reports the C driver's instruction
# counts. Then on 4 harts, with the matrix products on 1 and on 4
# threads: the same tokens and logits, and the tokens per second.
# Skipped when the model is not converted (`make trilm`).
cd "$(dirname "$0")/../.."
TLM=out/trilm/trilm99m.tlm
PY=out/trilm/venv/bin/python
if [ ! -f $TLM ] || [ ! -x $PY ]; then
    echo "ok   trilm (skipped: no model (run make trilm))"
    exit 0
fi
O=out/test-trilm
D=out/test-trilm.img
rm -rf $O
mkdir -p $O/a $O/b $O/c $O/d
trap 'rm -f $D $D.new' EXIT INT TERM
fail=0
printf '#n=12\n#temp=0\n#trace=1\nThe capital of France is\n' > $O/a/prompt.txt
printf '#n=8\n#temp=800\n#seed=7\n#trace=1\nOnce upon a time\n' > $O/b/prompt.txt
# the tokenizer's corners: a space run, a tab, a contraction, digits,
# accented letters, <|endoftext|>, a second line
# options only: no prompt, so the program's example
printf '#n=4\n#temp=0\n#trace=1\n' > $O/d/prompt.txt
printf '#n=3\n#temp=0\n#trace=1\nCaf\303\251  na\303\257ve\tit'"'"'s 1958:<|endoftext|>x\n  y\n' > $O/c/prompt.txt
for r in a b c d; do
    (cd $O/$r && timeout 300 ../../../$PY -I ../../../tests/ty/pyrun.py ../../../nn/trilm/trilm.ty < prompt.txt) \
        > $O/$r.want 2> $O/$r.pyerr || { echo "FAIL trilm: CPython ($r)"; cat $O/$r.pyerr; fail=1; }
done

# an image with room for the model (install.sh puts it in)
# the model, the system (two kernel slots) and room to build programs
TRINIX_DISK_BLOCKS=$(( $(wc -c < $TLM) / 5832 + 24000 )) sh os/mkdisk.sh $D > $O/mkdisk.log || exit 1
out/tfs ls $D /var/db/nn | grep -q ' trilm99m.tlm$' || { echo "FAIL trilm: the model is not in the image"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
for d in /t /t/a /t/b /t/c /t/d; do out/tfs mkdir $D $d; done
out/tfs put $D $O/a/prompt.txt /t/a/prompt.txt
out/tfs put $D $O/b/prompt.txt /t/b/prompt.txt
out/tfs put $D $O/c/prompt.txt /t/c/prompt.txt
out/tfs put $D $O/d/prompt.txt /t/d/prompt.txt
cat > $O/guest.sh <<'EOF'
ty -c /usr/share/nn/trilm.ty -o /t/trilm
cd /t/a && /t/trilm < prompt.txt > out; echo $? > rc
cd /t/b && /t/trilm < prompt.txt > out; echo $? > rc
cd /t/c && /t/trilm < prompt.txt > out; echo $? > rc
cd /t/d && /t/trilm < prompt.txt > out; echo $? > rc
trilm -b -n 2 The capital of France is > /t/bench.out
echo trilm-tests-done
EOF
out/tfs put $D $O/guest.sh /t/run.sh
timeout -k 10 600 out/trivm -q -d $D out/bios.trx > $O/console.log 2>&1 <<'EOS'
sh /t/run.sh
shutdown 0
EOS
grep -q '^trilm-tests-done' $O/console.log || { echo "FAIL trilm: the guest script did not finish (see $O/console.log)"; fail=1; }
for r in a b c d; do
    out/tfs cat $D /t/$r/out > $O/$r.got 2> /dev/null
    rc=$(out/tfs cat $D /t/$r/rc 2> /dev/null)
    if [ "$rc" != 0 ] || ! cmp -s $O/$r.got $O/$r.want; then
        echo "FAIL trilm ($r: exit $rc)"
        diff $O/$r.got $O/$r.want | head -10
        fail=1
    fi
done
# again on 4 harts: the products split between 4 threads (and on one,
# TRILM_THREADS=1) must give the same tokens and logits
cat > $O/guest4.sh <<'EOF'
cd /t/a && TRILM_THREADS=1 /t/trilm < prompt.txt > out1; cd /t/a && /t/trilm < prompt.txt > out4
cd /t/b && TRILM_THREADS=1 /t/trilm < prompt.txt > out1; cd /t/b && /t/trilm < prompt.txt > out4
TRILM_THREADS=1 trilm -b -n 8 The capital of France is > /t/bench1.out
trilm -b -n 8 The capital of France is > /t/bench4.out
TRILM_THREADS=1 trilm -v -n 40 Once upon a time > /t/long1
trilm -v -n 40 Once upon a time > /t/long4
echo trilm-smp-done
EOF
out/tfs put $D $O/guest4.sh /t/run4.sh
timeout -k 10 600 out/trivm -q -c 4 -d $D out/bios.trx > $O/console4.log 2>&1 <<'EOS'
sh /t/run4.sh
shutdown 0
EOS
grep -q '^trilm-smp-done' $O/console4.log || { echo "FAIL trilm: the 4-hart script did not finish (see $O/console4.log)"; fail=1; }
for r in a b; do
    for n in 1 4; do
        out/tfs cat $D /t/$r/out$n > $O/$r.got$n 2> /dev/null
        cmp -s $O/$r.got$n $O/$r.want || { echo "FAIL trilm ($r, 4 harts, $n threads)"; diff $O/$r.got$n $O/$r.want | head -5; fail=1; }
    done
done
for n in 1 4; do out/tfs cat $D /t/bench$n.out > $O/bench$n.out 2> /dev/null; done
# 44 positions: attention too is split between the threads from 32 on
for n in 1 4; do out/tfs cat $D /t/long$n > $O/long$n 2> /dev/null; done
if [ $(grep -c 'logit' $O/long1) -lt 30 ] || ! cmp -s $O/long1 $O/long4; then
    echo "FAIL trilm (40 tokens, 4 harts: 4 threads differ from 1)"; diff $O/long1 $O/long4 | head -5; fail=1
fi
tps() { sed -n 's/.*tokens in [0-9]* ms: \([0-9.]*\) tokens\/s.*/\1/p' $1; }
out/tfs cat $D /t/bench.out > $O/bench.out 2> /dev/null
per=$(sed -n 's/.*layers \([0-9]*\) thousand instructions, head \([0-9]*\) thousand.*/\1k + \2k/p' $O/bench.out)
[ $fail -eq 0 ] && echo "ok   trilm (TriLM 99M in Tryton: 27 tokens and logits from 4 prompts on stdin equal CPython's; $(head -1 $O/a.got | cut -c1-60)...; instructions per token: $per; 4 harts: $(tps $O/bench1.out) tokens/s on 1 thread, $(tps $O/bench4.out) on 4)"
exit $fail
