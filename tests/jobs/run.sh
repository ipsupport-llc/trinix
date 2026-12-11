#!/bin/sh
# tests/jobs/run.sh [trivm|riscv64] - job control (docs/OS.md "Job
# control", the handbook's chapter 3) at 2 harts: the kernel's stop and
# continue through os/tests/jobtest.c (waitpid's WUNTRACED, WCONTINUED,
# WNOHANG, SIGCHLD, a stopped sleeper, orphaned groups, threads, a stop
# overtaken by a continue, forks while the group stops), then
# sh on the console: ^Z on a foreground job and a pipeline (also on a
# long one whose first command reads while the shell still starts the
# others, which once hung the shell), ps and /proc
# showing T, jobs, bg, fg, kill and wait with %n %+ %- %% %?string, a
# background job that reads the terminal (SIGTTIN), a nested
# interactive sh that leaves a stopped job (orphaned: SIGHUP and
# SIGCONT end it), wait in a subshell, set -m in a script, jobs in a
# pipeline and a subshell (the shell's jobs), fg in a subshell (no job
# control), an interactive sh started in the background, also with -m
# (it stops for tty input), ^\ while the shell reads (it ignores
# SIGQUIT), and a login shell that leaves a stopped job: the next login
# shell takes the console although its foreground group is gone.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=jobs; D=out/test-jobs.img; emu="-c 2"; boot=out/bios.trx ;;
riscv64) N=rv64jobs; D=out/test-rv64jobs.img; emu="-m rv64 --no-host-calls -c 2"; boot=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
fail=0
MACHINE=$M sh os/mkdisk.sh $D >/dev/null || { echo "FAIL $N: mkdisk"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
# the script goes to a file first: a here-document inside $( ) loses
# the backslash of a line "^\" (Ctrl-\) in some shells
cat > $D.script <<'EOS'
?Type 'help'
jobtest
?^jobtest done
spin Z 1000
?^Z 0
^Z
?Stopped +spin Z 1000$
ps | grep 'spin Z'
?spin Z 1000$
grep State /proc/$(jobs -p)/status
?^State:
jobs
?^\[1\]\+ +Stopped +spin Z 1000$
bg
?^\[1\]\+ spin Z 1000 &$
?^Z [0-9]+$
jobs %1
?^\[1\]\+ +Running +spin Z 1000$
fg %1
?^spin Z 1000$
?^Z [0-9]+$
^Z
?Stopped +spin Z 1000$
kill %1; wait %1; echo "killed-stopped $?"
?^killed-stopped
cat | cat
through-the-pipe
?^through-the-pipe$
^Z
?Stopped +cat \| cat$
kill -KILL %%; wait %%; echo "pipeline $?"
?^pipeline
cat | cat | cat | cat | cat | cat | cat | cat
long-pipe
?^long-pipe$
^Z
?Stopped +cat \| cat \| cat
echo "long-stopped $?"
?^long-stopped
kill -KILL %%; wait %%; echo "long-killed $?"
?^long-killed
spin A 1000 > /dev/null &
?^\[1\] [0-9]+$
spin B 1000 > /dev/null &
?^\[2\] [0-9]+$
jobs
?^\[1\]- +Running +spin A 1000$
?^\[2\]\+ +Running +spin B 1000$
jobs | sed 's/^/piped: /'; (jobs) | sed 's/^/sub: /'; (fg %1); echo "fg-in-subshell $?"
?^fg-in-subshell
kill -STOP %?A; jobs %1
?^\[1\]- +Stopped +spin A 1000$
kill %-; wait %1; echo "minus $?"
?^minus
kill %+; wait %2; echo "plus $?"
?^plus
jobs; echo "no-jobs-left"
?^no-jobs-left
cat &
?^\[1\] [0-9]+$
p=$!; while ! grep -q 'T (stopped)' /proc/$p/status; do sleep 1; done; jobs
?^\[1\]\+ +Stopped \(tty input\) +cat$
fg
?^cat$
typed-to-cat
?^typed-to-cat$
^D
echo "cat-done $?"
?^cat-done
sh
echo "inner $$"
?^inner
spin Q 1000
?^Q 0$
^Z
?Stopped +spin Q 1000$
jobs -p > /tmp/q.pid; exit
p=$(cat /tmp/q.pid); while [ -d /proc/$p ]; do sleep 1; done; echo "orphan-gone"
?^orphan-gone
(spin W 1 > /dev/null & wait; echo "subshell-waited $?")
?^subshell-waited
echo "$(spin V 1 > /dev/null & wait; echo captured-waited)"
?^captured-waited
sh -c 'set -m; spin M 1 > /dev/null & jobs; wait %1; echo "set-m $?"'
?^set-m
sh &
?^\[1\] [0-9]+$
p=$!; while ! grep -q 'T (stopped)' /proc/$p/status; do sleep 1; done; jobs
?^\[1\]\+ +Stopped \(tty input\) +sh$
kill -KILL %1; wait %1; echo "bg-sh $?"
?^bg-sh
sh -m &
?^\[1\] [0-9]+$
p=$!; while ! grep -q 'T (stopped)' /proc/$p/status; do sleep 1; done; jobs
?^\[1\]\+ +Stopped \(tty input\) +sh -m$
kill -KILL %1; wait %1; echo "bg-sh-m $?"
?^bg-sh-m
echo "reading"; read x; echo "quit-survived <$x>"
?^reading$
^\
typed-after-quit
?^quit-survived
echo "outer-back"
?^outer-back
spin L 1000
?^L 0$
^Z
?Stopped +spin L 1000$
exit
?Type 'help'
echo "relogin-ok"
?^relogin-ok
shutdown 0
EOS
got=$(python3 -I tests/lib/drive.py -t 600 -- out/trivm $emu -d $D $boot < $D.script 2>&1)
rc=$?
rm -f $D.script
plain=$(printf '%s\n' "$got" | sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //')
want() {   # want LINE...: each line appears
    for w in "$@"; do
        printf '%s\n' "$plain" | grep -qxF -- "$w" || { echo "FAIL $N: missing '$w'"; fail=1; }
    done
}
want "sigstop: stopped by 19" "state after stop: T" "sigchld on stop: 1" "stop reported once: 0" \
    "sigcont: continued" "state after cont: R" "sigtstp: stopped by 20" "sigkill while stopped: killed by 9" \
    "stop without WUNTRACED: 0" "sigterm while stopped: T" "sigterm after cont: killed by 15" \
    "woken while stopped: T, waitpid 0" "sleeper after cont: exit 7" "sigtstp caught: c" "sigtstp ignored: R" \
    "orphan sigtstp: R" "orphan sigstop: T" "threads stop: stopped by 19" "threads cont: continued" \
    "threads kill: killed by 9" "stop after cont: 0" "cont after stop: continued" \
    "forks while stopping: 0 ran" "jobtest done" \
    "State:	T (stopped)" "killed-stopped 143" "pipeline 137" "long-stopped 148" "long-killed 137" "minus 143" "plus 143" "no-jobs-left" \
    "cat-done 0" "orphan-gone" "subshell-waited 0" "captured-waited" "set-m 0" "bg-sh 137" "outer-back" "relogin-ok" \
    "fg-in-subshell 1" "bg-sh-m 137" "quit-survived <typed-after-quit>" \
    "tostop write: stopped by 22" "background tcsetattr: stopped by 22" "background read: stopped by 21"
printf '%s\n' "$plain" | grep -qE '^ *[0-9]+ +[0-9]+ +[0-9]+ T +[0-9]+ spin Z 1000$' ||
    { echo "FAIL $N: ps does not show spin Z stopped (T)"; fail=1; }
printf '%s\n' "$plain" | grep -qE '^\[1\]\+ +Running +spin M 1$' || { echo "FAIL $N: set -m: no job listed"; fail=1; }
printf '%s\n' "$plain" | grep -qE '^piped: \[1\]- +Running +spin A 1000$' || { echo "FAIL $N: jobs in a pipeline"; fail=1; }
printf '%s\n' "$plain" | grep -qE '^sub: \[2\]\+ +Running +spin B 1000$' || { echo "FAIL $N: jobs in a subshell"; fail=1; }
printf '%s\n' "$plain" | grep -q 'not-stopped' && { echo "FAIL $N: a background write with TOSTOP went through"; fail=1; }
printf '%s\n' "$plain" | grep -q '^\^Z' || { echo "FAIL $N: ^Z not echoed"; fail=1; }
printf '%s\n' "$plain" | grep -q 'trinix: shutdown' || { echo "FAIL $N: no shutdown"; fail=1; }
[ $rc -eq 0 ] || { echo "FAIL $N: drive exit $rc"; fail=1; }
[ $fail -eq 0 ] && echo "ok   $N: kernel stop/continue, waitpid, ^Z, jobs, bg, fg, kill/wait %job, SIGTTIN" ||
    { echo "--- console"; printf '%s\n' "$got"; }
exit $fail
