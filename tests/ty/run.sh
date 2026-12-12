#!/bin/sh
# tests/ty/run.sh - differential tests of Tryton (docs/TRYTON.md). Each
# tests/ty/*.ty is a Python 3 program: the host's python3 runs it (with
# the ternary builtins of tests/ty/tryton.py) for the reference output,
# then ty compiles and runs it inside trinix. stdout and the exit status
# must be the same. One boot runs every test; the results are read back
# from the image with tfs cat.
#
# Programs run in a scratch directory on the host and in /t in trinix,
# next to the data files they read (tests/ty/*.tnn, *.txt). /var/db/nn is the
# repository's nn/ on the host (pyrun.py).
#
# Also checked in the same boot: ty -c builds a program, and ty builds
# itself inside trinix with cc and prints the same C as the host's ty.
# Every program runs a second time with TY_GCSTRESS=1 (the collector
# before every allocation, docs/TRYTON-MEMORY.md); gc*.ty instead runs
# once with TY_GCSTATS=1, and its heap must stay small.
#
# TY_PART=programs runs the programs (and the host checks), TY_PART=stress
# the collector's stress runs, ty -c and the self-build, each in a boot
# of its own (suite NAMEgc); unset, both in one boot. run-all.sh splits
# riscv64's, the slowest suite, into the two.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=ty; emu=""; boot=out/bios.trx; wait=900 ;;
# riscv64 in the emulator is slower; every program also runs collecting at
# every allocation: on a busy CI host the guest took over 900 s (2026-12-04)
riscv64) N=rv64ty; emu="-m rv64 --no-host-calls"; boot=out/riscv64/bios.elf; wait=3000 ;;
*) exit 2 ;;
esac
PART=${TY_PART:-all}
case $PART in all|programs) ;; stress) N=${N}gc ;; *) echo "FAIL $N: TY_PART is programs or stress"; exit 2 ;; esac
progs() { [ $PART != stress ]; }
stressed() { [ $PART != programs ]; }
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p "$O/host" || exit 1
cp tests/ty/*.ty tests/ty/*.tnn tests/ty/*.txt tests/ty/*.stdin "$O/host" || exit 1
for f in tests/ty/modules*.py; do cp "$f" "$O/host" || exit 1; done
trap 'rm -f $D $D.new' EXIT INT TERM
fail=0
TESTS=${TY_TESTS:-$(cd tests/ty && ls *.ty | sed "s/\.ty$//")}   # TY_TESTS="a b": only those
# Some scalar values do not fit in one tryte.
if [ "$M" = trivm ]; then
    TESTS=$(for n in $TESTS; do echo "$n"; done | grep -v '^rv64-')
fi
STRESS=$(for n in $TESTS; do echo $n; done | grep -v '^gc')   # gc*.ty: too long for it
# riscv64: all of them under the stress take over 40 minutes on a busy CI
# host; a set that reaches the collector's paths there (strings and
# UTF-8, lists, dicts, exceptions, files, JSON, bytes, comprehensions);
# TY_RV64_STRESS=all stresses every program
if [ "$M" = riscv64 ] && [ "${TY_RV64_STRESS:-}" != all ]; then
    STRESS=$(for n in $STRESS; do echo $n; done | grep -xE 'basic|strings|strmethods|unicode|rv64-unicode|lists|dicts|exceptions|files|jsons|bytes|comprehensions|iterators|defargs|loopelse|randoms|nested|snake|modules')
fi

# NAME.args, if there, has the program's arguments (sys.argv); NAME.stdin
# its standard input (else /dev/null)
args() { [ -f tests/ty/$1.args ] && cat tests/ty/$1.args; }
input() { [ -f tests/ty/$1.stdin ] && echo $1.stdin || echo /dev/null; }
# gc*.ty run with the collector's counts on stderr (NAME.stats): their
# heap must stay under GCHEAP trytes (a sixth of a process's 3^16)
GCHEAP=7174453
stats() { case $1 in gc*) [ "$2" ] && echo " 2> $1.stats" || echo "TY_GCSTATS=1 ";; esac; }

# the compiler on the host (system cc): -C output is the reference for
# the self-build check
${CC:-cc} -O1 -w -o $O/ty os/bin/ty/*.c || { echo "FAIL ty (host build)"; exit 1; }
for n in $TESTS; do
    a=$(args $n)
    i=$(input $n)
    (cd "$O/host" && python3 -I ../../../tests/ty/pyrun.py $n.ty $a < $i) > $O/$n.want 2> $O/$n.pyerr
    rc=$?
    echo "$rc" > $O/$n.wantrc
    (cd tests/ty && TRYTONPATH=../../os/share/tryton ../../$O/ty -C $n.ty) > $O/$n.c 2> $O/$n.cerr || { echo "FAIL $n (ty -C on the host)"; cat $O/$n.cerr; fail=1; }
done
# what v1 cannot compile with Python's meaning is a compile-time error:
# tests/ty/reject/*.ty start with "# error: <part of the message>"
nrej=0
progs && for t in tests/ty/reject/*.ty; do
    want=$(head -1 $t | sed 's/^# error: //')
    if $O/ty -C $t > /dev/null 2> $O/reject.err; then
        echo "FAIL reject/$(basename $t): ty accepted it"; fail=1
    elif ! grep -qF -- "$want" $O/reject.err; then
        echo "FAIL reject/$(basename $t): wanted '$want', got: $(cat $O/reject.err)"; fail=1
    else
        nrej=$((nrej + 1))
    fi
done

# the programs run in LANES subshells side by side on as many harts,
# program k in lane k mod LANES; each writes files of its own, so the
# order they finish in changes nothing
LANES=${TY_LANES:-4}
emu="$emu -c $LANES"
lanes() {   # lanes CMD...: each command (spaces as \001) in its lane, then wait
    i=0
    while [ $i -lt $LANES ]; do
        printf '('
        k=0
        for c in "$@"; do
            [ $((k % LANES)) -eq $i ] && printf '%s; ' "$(echo "$c" | tr '\001' ' ')"
            k=$((k + 1))
        done
        printf 'true) &\n'
        i=$((i + 1))
    done
    echo wait
}
MACHINE=$M sh os/mkdisk.sh $D > /dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs mkdir $D /t
{
    echo "cd /t"
    if progs; then
        lanes $(for n in $TESTS; do echo "$(stats $n)ty $n.ty $(args $n) < $(input $n) > $n.out$(stats $n 2); echo \$? > $n.rc" | tr ' ' '\001'; done)
    fi
    if stressed; then
        # the collector's stress mode: a collection before every allocation,
        # freed blocks poisoned (os/lib/tygc.c); the output must not change
        lanes $(for n in $STRESS; do echo "TY_GCSTRESS=1 ty $n.ty $(args $n) < $(input $n) > $n.sout; echo \$? > $n.src" | tr ' ' '\001'; done)
        echo "ty -c basic.ty -o basic && ./basic > basic.out2; echo \$? > basic.rc2"
        echo "ty -c modules.ty -o modulesbin && ./modulesbin > modules.out2; echo \$? > modules.rc2"
        echo "ty -C basic.ty > basic.c1"
        echo "cc -o /tmp/ty2 /usr/src/bin/ty/*.c && /tmp/ty2 -C basic.ty > basic.c2"
    fi
    echo "echo ty-tests-done"
} > $O/guest.sh
out/tfs put $D $O/guest.sh /t/run.sh
for n in $TESTS; do out/tfs put $D tests/ty/$n.ty /t/$n.ty; done
for f in tests/ty/modules*.py; do out/tfs put $D $f /t/$(basename $f); done
for f in tests/ty/*.tnn tests/ty/*.txt tests/ty/*.stdin; do out/tfs put $D $f /t/$(basename $f); done
timeout $wait out/trivm $emu -q -d $D $boot > $O/console.log 2>&1 <<'EOS'
sh /t/run.sh
shutdown 0
EOS
grep -q '^ty-tests-done' $O/console.log || { echo "FAIL $N: the guest script did not finish (see $O/console.log)"; fail=1; }

pass=0
progs && for n in $TESTS; do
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
progs && for n in $TESTS; do
    case $n in gc*) ;; *) continue;; esac
    heap=$(out/tfs cat $D /t/$n.stats 2> /dev/null | sed -n 's/^gc: .*, heap \([0-9]*\)$/\1/p')
    if [ -z "$heap" ] || [ "$heap" -ge $GCHEAP ]; then
        echo "FAIL $n: the heap grew to ${heap:-?} trytes (limit $GCHEAP): $(out/tfs cat $D /t/$n.stats 2> /dev/null)"
        fail=1
    else
        gcinfo="$gcinfo; $n: $(out/tfs cat $D /t/$n.stats | sed 's/^gc: //')"
    fi
done
nstress=0
stressed && for n in $STRESS; do
    out/tfs cat $D /t/$n.sout > $O/$n.sgot 2> /dev/null
    rc=$(out/tfs cat $D /t/$n.src 2> /dev/null)
    if [ "$rc" != "$(cat $O/$n.wantrc)" ] || ! cmp -s $O/$n.sgot $O/$n.want; then
        echo "FAIL $n under TY_GCSTRESS=1 (exit $rc, python $(cat $O/$n.wantrc))"
        diff $O/$n.sgot $O/$n.want | head -10
        fail=1
    else
        nstress=$((nstress + 1))
    fi
done
if stressed; then
    out/tfs cat $D /t/basic.out2 > $O/basic.got2 2> /dev/null
    [ "$(out/tfs cat $D /t/basic.rc2 2> /dev/null)" = 0 ] && cmp -s $O/basic.got2 $O/basic.want ||
        { echo "FAIL ty -c: the built program differs"; fail=1; }
    out/tfs cat $D /t/modules.out2 > $O/modules.got2 2> /dev/null
    [ "$(out/tfs cat $D /t/modules.rc2 2> /dev/null)" = 0 ] && cmp -s $O/modules.got2 $O/modules.want ||
        { echo "FAIL ty -c modules: the built program differs"; fail=1; }
    out/tfs cat $D /t/basic.c1 > $O/basic.c1 2> /dev/null
    out/tfs cat $D /t/basic.c2 > $O/basic.c2 2> /dev/null
    cmp -s $O/basic.c1 $O/basic.c && cmp -s $O/basic.c2 $O/basic.c ||
        { echo "FAIL ty self-build: /bin/ty -C, a ty built inside trinix and the host's ty differ"; fail=1; }
fi
if [ $fail -eq 0 ]; then
    case $PART in
    all) echo "ok   $N ($pass programs print what CPython prints, $nstress also when collecting at every allocation, $nrej unsupported ones rejected; ty -c; ty builds itself in trinix$gcinfo)" ;;
    programs) echo "ok   $N ($pass programs print what CPython prints, $nrej unsupported ones rejected$gcinfo)" ;;
    stress) echo "ok   $N ($nstress programs print the same when collecting at every allocation; ty -c; ty builds itself in trinix)" ;;
    esac
fi
if progs; then
    python3 -I tests/ty/hostpty.py || fail=1
    python3 -I tests/ty/pty.py "$M" || fail=1
fi
exit $fail
