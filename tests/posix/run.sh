#!/bin/sh
# tests/posix/run.sh [trivm|riscv64] - POSIX tier 1, part A, at 4 harts
# (os/tests/posixtest.c): mmap/munmap/mprotect (anonymous, shared over
# fork and threads, files private and shared, no frames lost), signal
# masks and sigsuspend, interval timers, posix_spawn, ftw/nftw,
# wordexp, semaphores (threads, processes over MAP_SHARED, named);
# then os/tests/masktest.c: the mask back after a handler, sigsuspend
# not ended by an ignored or a stop signal, SIG_IGN discarding a
# pending signal, a pending signal kept when its thread ends and over
# exec; then os/tests/sigacttest.c: sigaction's read, sa_mask and the
# handler's own signal, SA_NODEFER, SA_RESETHAND, SA_SIGINFO (kill,
# SIGCHLD's codes, SA_NOCLDSTOP), faults to a handler with their
# address, EINTR and SA_RESTART, sleeps ended early, sigsetjmp's mask,
# the old call (35); then os/tests/calltest.c: rename onto the same file and without write
# permission on the target directory, klog's append for root only,
# flock(), chroot, named pipes and mknod, nice values (a spinner at nice
# 19 among more spinners than harts gets far fewer ticks), sync, fsync
# and fdatasync, names of 255 characters (and 256 refused); then os/tests/fifotest.c: the open of a named pipe
# (both orders, O_NONBLOCK, two readers, a writer come and gone, one
# whose open failed with EMFILE, EINTR, a killed and a stopped opener,
# pairs racing on every hart); then os/tests/libctest.c: strtol's
# range, sem_open's new file where none can be planted, wordexp's
# WRDE_NOCMD inside ${ }, posix_spawn from two threads, pututxline
# from racing processes, who over a crafted record file; then the BSD
# functions. The
# emulator's $TRIVM_FLUSH_LOG must show the disk flushed at boot (the
# kernel's probe), by each of calltest sync's three calls and sync(1),
# and at power-off.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=posix; D=out/test-posix.img; emu="-c 4 -s out/os/kernel.map"; boot=out/bios.trx; t=300 ;;
riscv64) N=rv64posix; D=out/test-rv64posix.img; emu="-m rv64 --no-host-calls -c 4"; boot=out/riscv64/bios.elf; t=600 ;;
*) exit 2 ;;
esac
fail=0
MACHINE=$M sh os/mkdisk.sh $D >/dev/null || { echo "FAIL $N: mkdisk"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
cases="mmap mshare mfile mleak sig timer spawn ftw wordexp sem semproc semname"
masks="handler ignore stop purge thread exec"
sigs="query defer nodefer reset info chld segv fpe eintr restart sleep jmp legacy lock nested"
calls="rename klog flock chroot fifo nice sync names"
libc="strtol semtmp nocmd spawnrace utmpx who excl fpos bsd cow kq"
fifos="order nonblock meet gone emfile intr kill stop harts"
script="?Type 'help'"
for c in $cases; do script="$script
posixtest $c; echo \"status $c \$?\"
?^status $c"; done
for c in $masks; do script="$script
masktest $c; echo \"status m$c \$?\"
?^status m$c"; done
for c in $sigs; do script="$script
sigacttest $c; echo \"status s$c \$?\"
?^status s$c"; done
for c in $calls; do script="$script
calltest $c; echo \"status $c \$?\"
?^status $c"; done
for c in $fifos; do script="$script
fifotest $c; echo \"status $c \$?\"
?^status $c"; done
for c in $libc; do script="$script
libctest $c; echo \"status $c \$?\"
?^status $c"; done
script="$script
sync; echo \"status synccmd \$?\"
?^status synccmd
shutdown 0"
L=$PWD/$D.flush
rm -f $L
got=$(printf '%s\n' "$script" | TRIVM_FLUSH_LOG=$L python3 -I tests/lib/drive.py -t $t -- out/trivm $emu -d $D $boot 2>&1)
plain=$(printf '%s\n' "$got" | sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/^[^ ]*[$#] //')
for c in $cases $calls $fifos $libc; do
    printf '%s\n' "$plain" | grep -qxF "$c ok" || { echo "FAIL $N: $c"; fail=1; }
    printf '%s\n' "$plain" | grep -qxF "status $c 0" || { echo "FAIL $N: $c status"; fail=1; }
done
for c in $masks; do
    printf '%s\n' "$plain" | grep -qxF "$c ok" || { echo "FAIL $N: masktest $c"; fail=1; }
    printf '%s\n' "$plain" | grep -qxF "status m$c 0" || { echo "FAIL $N: masktest $c status"; fail=1; }
done
for c in $sigs; do
    printf '%s\n' "$plain" | grep -qxF "$c ok" || { echo "FAIL $N: sigacttest $c"; fail=1; }
    printf '%s\n' "$plain" | grep -qxF "status s$c 0" || { echo "FAIL $N: sigacttest $c status"; fail=1; }
done
printf '%s\n' "$plain" | grep 'FAILED' && fail=1
printf '%s\n' "$plain" | grep -qxF "status synccmd 0" || { echo "FAIL $N: sync(1)"; fail=1; }
flushes=$(sed 's/ clean$//' $L 2>/dev/null | tr '\n' ' ')   # " clean": nothing written since the last (tests/isa)
[ "$flushes" = "guest guest guest guest guest halt " ] ||
    { echo "FAIL $N: the disk's flushes (want 'guest' x5, then 'halt'): $flushes"; fail=1; }
[ "$(head -1 $L)" = guest ] || { echo "FAIL $N: the boot's flush did nothing (want 'guest'): $(head -1 $L)"; fail=1; }
d=$(printf '%s\n' "$plain" | grep -m1 '^drive: ')
[ -n "$d" ] && { echo "FAIL $N: $d"; fail=1; }
[ $fail -eq 0 ] || printf '%s\n' "$got" | tail -40
rm -f $D $D.new $L
[ $fail -eq 0 ] && echo "ok   $N (4 harts: mmap, shared and file mappings, no lost frames, signal masks, sigsuspend, itimer, posix_spawn, nftw, wordexp, semaphores; masks after handlers, in sigsuspend, over thread exit and exec; sigaction's mask, flags and siginfo, faults to handlers, EINTR, sigsetjmp; rename, klog, flock, chroot, FIFOs, nice, sync, names of 255; FIFO opens: orders, O_NONBLOCK, two readers, EINTR, kill, stop, racing pairs; strtol, sem_open, wordexp, spawn race, utmpx race, who, O_EXCL/O_NOFOLLOW, mkstemp and the BSD functions; the disk flushed by sync and at power-off)"
[ $fail -eq 0 ]
