#!/bin/sh
# tests/threads/run.sh [trivm|riscv64] - threads at 4 harts
# (os/tests/thrtest.c; on riscv64 the firmware starts the harts through
# SBI): create
# and join, mutex, conditions, barrier, futex, errno per thread, malloc
# and stdio from several threads, fork in a threaded process (three
# rounds of these), detached threads, once, keys, a recursive mutex,
# pthread_atfork, exit() from a thread ends the process, exec from a
# thread, ^C, a stack overflow hits the guard page, sbrk shrinking
# under a reading thread (TLB shootdown) faults instead of reading the
# old page, and one TCP socket over lo shared by threads (tcpshare: two
# readers, a close, a reset and an munmap while one copies).
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=threads; D=out/test-threads.img; emu="-c 4 -s out/os/kernel.map"; boot=out/bios.trx; t=300 ;;
riscv64) N=rv64threads; D=out/test-rv64threads.img; emu="-m rv64 --no-host-calls -c 4"; boot=out/riscv64/bios.elf
    t=900 ;;   # a step of 30-70 s alone took over 300 s with every suite running (four-hart self-builds)
*) exit 2 ;;
esac
fail=0
MACHINE=$M sh os/mkdisk.sh $D >/dev/null || { echo "FAIL $N: mkdisk"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
got=$(python3 -I tests/lib/drive.py -t $t -- out/trivm $emu -d $D $boot 2>&1 <<'EOS'
?Type 'help'
thrtest all 3
?^nharts
thrtest create 300
?^nharts
thrtest misc
?^nharts
thrtest forkstdio
?^nharts
thrtest stdioblock
?^nharts
thrtest sigthread
?^nharts
thrtest cancel
?^nharts
thrtest tcpshare
?^nharts
thrtest exitblock; echo "exitblock status $?"
?^exitblock status
thrtest exit; echo "status $?"
?^status
thrtest exec; echo "status $?"
?^status
thrtest guard; echo "status $?"
?^status
thrtest shrink; echo "status $?"
?^status
thrtest shrink; echo "status $?"
?^status
thrtest shrink; echo "status $?"
?^status
thrtest stdio > /tmp/so; echo "torn $(grep -cv '^line [0-3] [0-9]* of thread [0-3]$' /tmp/so)"
?^torn
thrtest spin
?^spinning
^C
echo after-ctrl-c
?^after-ctrl-c
shutdown 0
EOS
)
plain=$(printf '%s\n' "$got" | sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/^[^ ]*[$#] //')
want() {   # want COUNT LINE: LINE appears COUNT times
    n=$(printf '%s\n' "$plain" | grep -cxF -- "$2")
    [ "$n" -eq "$1" ] || { echo "FAIL $N: '$2' $n times, not $1"; fail=1; }
}
for c in "create ok 40" "mutex ok 80000" "cond ok 250500" "barrier ok 50 rounds" "futex ok" "errno ok" \
         "malloc ok" "fork child ok" "fork ok"; do
    want 3 "$c"
done
want 1 "create ok 300"
want 1 "misc ok"
want 1 "forkstdio ok"         # fork while a thread is in fopen and printf("%f")
want 1 "tcpshare ok"         # two readers of one TCP socket; close, reset, munmap while one copies
want 1 "cancel ok"           # read, cond_wait, sleep, disabled, asynchronous, cleanup handlers
want 1 "sigthread ok"         # raise, pthread_kill and SIGPIPE go to the thread
want 1 "stdioblock ok"        # output goes on while another stream's reader waits
want 2 "printed while a reader waits"
want 1 "exitblock status 3"   # exit() does not wait for a blocked reader
want 8 "nharts 4"            # all, create, misc, forkstdio, stdioblock, sigthread, cancel, tcpshare (stdio's goes to a file, spin never ends)
want 1 "status 7"
want 1 "exec ok"
want 1 "status 0"
want 4 "status 139"          # guard and three shrinks: SIGSEGV, core dumped
want 1 "torn 2"              # "stdio done" and "nharts 4" are the two other lines
want 1 "after-ctrl-c"
printf '%s\n' "$plain" | grep -q 'FAILED' && { echo "FAIL $N: a case failed"; fail=1; }
# drive.py gave up on a step, or the machine did not power off after the
# script (a hang at shutdown, with every hart's place in the log)
d=$(printf '%s\n' "$plain" | grep -m1 '^drive: ')
[ -n "$d" ] && { echo "FAIL $N: $d"; fail=1; }
n=$(printf '%s\n' "$plain" | grep -c 'segmentation fault (read) at')
[ "$n" -eq 3 ] || { echo "FAIL $N: $n shrink faults, not 3"; fail=1; }
[ $fail -eq 0 ] || printf '%s\n' "$got" | tail -40
rm -f $D $D.new
[ $fail -eq 0 ] && echo "ok   $N (4 harts: create/join, mutex, cond, barrier, futex, errno, malloc, stdio, fork; exit and exec from a thread, ^C, guard page, TLB shootdown on sbrk)"
exit $fail
