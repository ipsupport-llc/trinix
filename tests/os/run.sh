#!/bin/sh
# tests/os/run.sh - boot trinix on fresh disks and check the system end
# to end: files, pipes, faults, preemption, ^C, persistence, shutdown.
# The boots are independent but for session1 -> persistence, usock ->
# usock-reboot and the users -> login and power-loss pairs, so most of
# them run side by side on copies of the same new image.
cd "$(dirname "$0")/../.."
fail=0
D=${OS_IMG:-out/test-os.img}
# the boots' work directory after the image (out/test-os, smpos's
# out/test-os4): os and smpos run side by side under run-all
O=${D%.img}
rm -rf $O
mkdir -p $O
sh os/mkdisk.sh $D >/dev/null
out/tfs put $D tests/lib/autologin /etc/autologin
# syslogd is started by the suite itself (and a / it keeps open for
# writing cannot be remounted read-only)
printf '%s\n' 'syslogd_enable="NO"' > $D.rc.conf
out/tfs put $D $D.rc.conf /etc/rc.conf
rm -f $D.rc.conf
boot() { img=$1; shift; timeout -k 5 300 out/trivm -d $img out/bios.trx; }
# type into trinix when its output says so (tests/lib/drive.py): no
# fixed sleeps, so a loaded host only makes the suite slower
drive() { img=$1; shift; timeout -k 5 300 python3 -I tests/lib/drive.py -- out/trivm "$@" -d $img out/bios.trx; }
expect() {   # expect LABEL OUTPUT PATTERN...
    # A pattern must start an output line (after any shell prompt), so
    # the echo of the typed command never counts. "*text" = anywhere.
    label=$1; got=$2; shift 2
    for want in "$@"; do
        case "$want" in
        \**) printf '%s\n' "$got" | grep -qF -- "${want#?}" ;;
        *) printf '%s\n' "$got" | sed -E 's/^.*[$#] //' | awk -v p="$want" 'index($0, p) == 1 { f = 1 } END { exit !f }' ;;
        esac || { echo "FAIL $label: missing '$want'"; fail=1; }
    done
}
copyimg() { cp -c "$1" "$2" 2>/dev/null || cp "$1" "$2"; }

part_session() {
    img=$1
    fail=0
    out1=$( (cat tests/os/session1.txt; ) | boot $img 2>&1 ); rc=$?
    [ $rc -eq 0 ] || { echo "FAIL session1: exit code $rc"; fail=1; }
    expect session1 "$out1" "hello trinix" "some text" "2 3 15 /tmp/a/f.txt" \
        "crash[" "*segmentation fault (read) at 0" "*segmentation fault (write)" \
        "*division by zero" "*privileged operation at -1" "*core dumped to /tmp/core" "killed by SIGFPE: division by zero" "program /bin/crash (crash)" "*main+" "*_start+" "Filesystem" "/dev/disk" "kernel.ostype = trinix" "vm.page_size = 2187" "2" "core-in-dmesg" "/dev/disk on / type tfs (rw)" "N 3" "*/ remounted read-only (clean)" "*Read-only file system" "*/ remounted read-write" "*data blocks in use; clean" "still alive" \
        "or-works" "and-works" "fsstress ok" "limtest ok" "  PID  PPID  UID STATE" "Name:	cat" "Pid:	" "cmdline" "status" "usr1 handled: 10" "alarm: 1" "child status 5, sigchld 1" "read after signal: n=1 c=x usr1=10" "writer to closed pipe: status -13" "ignored sigint ok" "terminated child status -15" "/root /bin:/sbin:/usr/bin:/pkg/bin" "x is hello, hello!" "Y=world" "Z=only-child" "Z after: []" "script args: one two" "running as /tmp/s.sh" "3000 3000 13893" "fptest ok" "jmptest ok" "*hello: loaded;" "hello            2187" "*hello: goodbye" "biotest ok" "scantest ok" "bigfile ok" "exec-args=200" "trinix trivm" "trinix version $(cat os/release) (trc" "model name      : trivm balanced-ternary RISC" "MemTotal:" "*load average: " "*BogoMIPS (lpj=" "3.142 0.5 1.234500e+04|" "0.0 0.5 1.0 1.5 2.0" "trinix: shutdown"
    # a pipe must deliver everything: cat F | wc == wc F
    n=$(printf '%s\n' "$out1" | sed -E 's/^.*[$#] //' | grep -c '^3000 3000 13893')
    [ "$n" -eq 2 ] || { echo "FAIL pipe: cat | wc differs from wc ($n)"; fail=1; }
    # preemption: the two spinners must interleave. A runs twice as long
    # as B, so B, started a moment later by the shell (later still on a
    # loaded host: fork and exec take wall time), still begins while A runs;
    # B's first step must then come before A's last.
    plain=$(printf '%s\n' "$out1" | sed -E 's/^[^ ]*[$#] //')
    a0=$(printf '%s\n' "$plain" | grep -n '^A 0' | head -1 | cut -d: -f1)
    b0=$(printf '%s\n' "$plain" | grep -n '^B 0' | head -1 | cut -d: -f1)
    a2=$(printf '%s\n' "$plain" | grep -n '^A 5' | head -1 | cut -d: -f1)
    if [ -z "$a0" ] || [ -z "$b0" ] || [ -z "$a2" ] || [ "$b0" -gt "$a2" ]; then
        echo "FAIL preemption: A/B did not interleave"; fail=1
    fi
    out3=$(printf 'cat /home/persist\nshutdown 7\n' | boot $img 2>&1); rc=$?
    expect persistence "$out3" "written before reboot"
    [ $rc -eq 7 ] || { echo "FAIL shutdown code: got $rc, want 7"; fail=1; }
    [ $fail -eq 0 ]
}

part_shell() {
    img=$1
    fail=0
    out4=$(boot $img < tests/os/session_sh.txt 2>&1)
    expect shell "$out4" "i=1" "i=3" "big" "n=3" "matched-h" "in f: a 2" "f returned 7" \
        "files:" "/bin/cat" "heredoc 5" "sh: nosuchcmd: command not found" "ls failed quietly" \
        "2" "/tmp" "/bin/ls exists" "/bin/cat exists" "multi-line-if" \
        "before" "set-e status 1" "script /tmp/args.sh 2 a b c" "a=first b=second third" \
        "x-42|   hi|" "default 5" "nofile 256 4096" "sub 50 50" "*(-n) 256" "soft 100 4096 100" \
        "*ulimit: open files: cannot modify limit: Operation not permitted"
    printf '%s\n' "$out4" | grep -q "^not-reached" && { echo "FAIL shell: set -e did not stop"; fail=1; }
    [ $fail -eq 0 ]
}

part_hostpower() {
    fail=0
    sh tests/lib/host-power.sh "$1" out/trivm -c 4 out/bios.trx || fail=1
    [ $fail -eq 0 ]
}

part_powerloss() {
    img=$1
    fail=0
    # power loss: a killed emulator leaves the disk not clean; the next boot
    # runs fsck before mounting it read-write, and the data is there
    drive $img -q > /dev/null 2>&1 <<'EOS'
mkdir -p /tmp/power-src/child /tmp/power-dst &&
    echo survived > /tmp/power-dst/note &&
    mv /tmp/power-src/child /tmp/power-dst/child &&
    rmdir /tmp/power-src && echo written-now
?^written-now
!kill
EOS
    outp=$(printf 'cat /tmp/power-dst/child/../note\nshutdown 0\n' | boot $img 2>&1)
    expect powerloss "$outp" "*NOT CLEAN (needs fsck)" "*init: / was not cleanly unmounted; checking it" "marked clean" "survived" "trinix: shutdown"
    out/tfs fsck $img > /dev/null || { echo "FAIL powerloss: image not clean after shutdown"; fail=1; }
    [ $fail -eq 0 ]
}

part_repair() {
    img=$1
    fail=0
    # An unclean image with both directory failures is repaired at boot.
    F=$O/repair-work.img
    if copyimg "$img" "$F" && sh tests/fsck/dirs.sh "$F" trivm prepare; then
        printf '?trivm: reboot\n?remounted read-write\nshutdown 0\n' |
            timeout -k 5 600 python3 -I tests/lib/drive.py -t 250 -- out/trivm -d "$F" out/bios.trx > "$F.log" 2>&1 &&
            grep -q 'has no "\.\.".*fixed' "$F.log" && grep -q 'is not in the tree.*moved' "$F.log" &&
            sh tests/fsck/dirs.sh "$F" trivm verify &&
            echo "ok   guest fsck -p restores .. and reconnects an orphan subtree" ||
            { cat "$F.log"; echo "FAIL guest directory repair"; fail=1; }
    else
        echo "FAIL prepare guest directory damage"
        fail=1
    fi
    rm -f "$F" "$F.log"
    [ $fail -eq 0 ]
}

part_single() {
    img=$1
    fail=0
    outs=$(printf 'runlevel\nshutdown 0\n' | timeout -k 5 60 out/trivm -q -B single -d $img out/bios.trx 2>&1)
    expect single "$outs" "*init: single-user mode" "N 1"
    [ $fail -eq 0 ]
}

part_locks() {
    img=$1
    fail=0
    # record locks (docs/OS.md "Record locks"): os/tests/locktest.c
    outl=$(printf 'locktest\nshutdown 0\n' | boot $img 2>&1)
    expect locks "$outl" "parent write lock 0+10: granted" "setlk on a held range: EAGAIN" \
        "getlk 5+10: write 0+10 held by parent" "read lock beside it: granted" "setlkw after the unlock: granted" \
        "getlk in the hole: free" "getlk over it all: read 0+40 held by parent" "getlk to the end: read 60+40 held by parent" \
        "getlk whole file: free" "after the holder exited: granted" "parent setlkw byte 1: EDEADLK" \
        "child setlkw byte 0: granted" "bad type: EINVAL" "write lock on a read-only descriptor: EBADF" "locktest done"
    [ $fail -eq 0 ]
}

part_usock() {
    img=$1
    fail=0
    # unix-domain sockets (docs/NET.md "Unix-domain sockets"): os/tests/usocktest.c,
    # then a socket node across a reboot (fsck on the host between)
    outu=$(printf 'usocktest\nusocktest keep\nshutdown 0\n' | boot $img 2>&1)
    expect usock "$outu" "pair: 6 chars, same" "pair back: back" "read after the peer closed: 0" \
        "write after the peer closed: EPIPE" "bind: ok, node is a socket" "open of the node: ENXIO" \
        "bind again: EADDRINUSE" "connect before listen: ECONNREFUSED" "accept: ok, peer pid the client, uid 0" \
        "from the client: peer /tmp/us.sock, peer pid the server" "accepted socket's name: /tmp/us.sock" \
        "client exit 0" "full buffer: 200000 chars through, writer exit 0" "accept with none waiting: EAGAIN" \
        "third connect over a backlog of 2: ECONNREFUSED" "poll on the listener: readable" \
        "queued client after the listener closed: read 0" "connect after the server closed: ECONNREFUSED" \
        "connect after unlink: ENOENT" "datagram: one from /tmp/us.dg1" "datagram: second" \
        "stream connect to a datagram name: EPROTOTYPE" "datagram pair: 1 then 2" \
        "connect by another user to a 0700 node: EACCES" "frames all back" "usocktest done" "keep: bound"
    out/tfs fsck $img 2>&1 | grep -q 'in use; clean$' || { echo "FAIL usock: the host's fsck with a socket node"; out/tfs fsck $img | tail -3; fail=1; }
    outu=$(printf 'usocktest stale\nshutdown 0\n' | boot $img 2>&1)
    expect usock-reboot "$outu" "stale node: a socket" "stale connect: ECONNREFUSED" "stale unlink: ok"
    [ $fail -eq 0 ]
}

part_services() {
    img=$1
    fail=0
    # services (docs/OS.md "Services"): off by default, sysrc and service
    out7=$(boot $img 2>&1 <<'EOS'
service -l
sysrc httpd_enable
service httpd status
service httpd start
sysrc httpd_enable=YES
service httpd start
service httpd status
p=$(cat /var/run/httpd.pid); for i in 1 2 3 4 5 6 7 8 9 10; do grep -q 'Uid:[[:space:]]*80$' /proc/$p/status && break; sleep 1; done; grep Uid /proc/$p/status
service -e
service httpd stop
service httpd status
sysrc -x httpd_enable
sysrc httpd_enable
cp /etc/rc.conf /tmp/rc.saved
seq 1 1100 | sed 's/.*/v&="&"/' >> /etc/rc.conf
sysrc v3=three > /dev/null
echo "sysrc-long v=$(grep -c '^v' /etc/rc.conf) $(sysrc v1100) $(sysrc v3)"
cp /tmp/rc.saved /etc/rc.conf
mkdir -p /tmp/rp/a; ln -s a /tmp/rp/l; ln -s /tmp/rp/l /tmp/rp/abs
echo "realpath $(readlink -f /tmp/rp/l/../abs/.)"
mkdir /tmp/inc; echo '#define V 7' > /tmp/inc/v.h
printf '#include "v.h"\nint main(void){return V + W;}\n' > /tmp/i.c
cc -I /tmp/inc -D W=2 -o /tmp/i /tmp/i.c; /tmp/i; echo "cc-separate=$?"
screen -dmS t sh
i=0; while [ "$i" -lt 60 ] && ! screen -ls | grep -q '[.]t'; do sleep 1; i=$((i+1)); done
screen -S t -X stuff 'echo stuffed > /tmp/stuffed\n'
i=0; while [ "$i" -lt 60 ] && [ ! -s /tmp/stuffed ]; do sleep 1; i=$((i+1)); done
screen -S t -X quit
i=0; while [ "$i" -lt 60 ] && screen -ls | grep -q '[.]t'; do sleep 1; i=$((i+1)); done
echo screen ok $(cat /tmp/stuffed)
shutdown 0
EOS
)
    expect services "$out7" "screen ok stuffed" "sysrc-long v=1100 v1100: 1100 v3: three" "realpath /tmp/rp/a" "cc-separate=9" \
        "dropbear" "httpd" "httpd_enable: NO" "httpd is not running." "httpd_enable: NO -> YES" \
        "Starting httpd." "httpd is running as pid" "Uid:	80" "/etc/rc.d/httpd" "Stopping httpd."
    [ $fail -eq 0 ]
}

part_syslog() {
    img=$1
    fail=0
    # Wait for socket and log events before advancing to the next step.
    outlog=$(boot $img 2>&1 <<'EOS'
waitfor() {
    i=0
    while [ "$i" -lt 60 ]; do
        "$@" && return 0
        sleep 1
        i=$((i+1))
    done
    echo "log event timed out: $*"
    return 1
}
mkdir -p /var/log/.syslog.cut123; echo half > /var/log/.syslog.cut123/log
service syslogd onestart
waitfor test -e /dev/log
test ! -e /var/log/.syslog.cut123 && echo log-tidied
su user -c 'logger -t test -p local4.warning before-rotation'
waitfor grep -q '<164> test: before-rotation' /var/log/messages
logger -t test -p local4.debug suppressed-debug
logger -t test filter-barrier
waitfor grep -q '<13> test: filter-barrier' /var/log/messages
if ! grep -q 'suppressed-debug' /var/log/messages; then echo log-filtered; fi
grep -q '<37> su\[[0-9]*\]: uid 0 became user' /var/log/messages && echo su-logged
echo log-delivered
mv /var/log/messages /var/log/messages.old
kill -HUP $(cat /var/run/syslogd.pid)
waitfor test -e /var/log/messages
logger -t test after-rotation
waitfor grep -q '<13> test: after-rotation' /var/log/messages
echo log-rotated
service syslogd stop
sysrc syslogd_flags="-s 0 -l info"
service syslogd onestart
sysrc httpd_flags="-p 8088 -d /var/www -u httpd"
service httpd onestart
waitfor grep -q 'serving /var/www on port 8088' /var/log/messages
wget -q -O /tmp/health 'http://127.0.0.1:8088/health?private-query'
if grep -q '"status": "ok"' /tmp/health &&
   grep -q '127.0.0.1 GET /health 200' /var/log/messages &&
   ! grep -q 'private-query' /var/log/messages; then echo httpd-logged; fi
ln -s /etc /var/www/etc-link
wget -q -O /tmp/leak http://127.0.0.1:8088/etc-link/passwd || echo httpd-link-refused
rm /var/www/etc-link
service httpd stop
sysrc -x httpd_flags
kill -USR1 $(cat /var/run/syslogd.pid)
waitfor grep -q '127.0.0.1 GET /health 200' /var/log/messages.1
echo log-signal-rotated
service syslogd stop
sysrc syslogd_flags="-s 100 -n 1 -l info"
service syslogd onestart
waitfor test -e /dev/log
logger -t rotate -p local4.info archived-abcdefghij-abcdefghij-abcdefghij-abcdefghij-abcdefghij
logger -t rotate -p local4.info current-abcdefghij-abcdefghij-abcdefghij-abcdefghij-abcdefghij
waitfor grep -q 'current-abcdefghij' /var/log/messages
grep -q 'archived-abcdefghij' /var/log/messages.1 && echo log-auto-rotated
service syslogd stop
sysrc -x syslogd_flags
test ! -e /dev/log && echo log-socket-removed
logger -s -t test offline
su user -c 'logger -t test user-offline'
dmesg | grep -q 'test: offline' && echo kernel-log-fallback
if ! dmesg | grep -q 'user-offline'; then echo kernel-log-separate; fi
shutdown 0
EOS
)
    if printf '%s\n' "$outlog" | grep -q '^log event timed out:'; then
        echo "FAIL syslog: an event timed out"
        fail=1
    fi
    expect syslog "$outlog" "log-tidied" "log-delivered" "log-filtered" "su-logged" "httpd-logged" "httpd-link-refused" "log-rotated" "log-signal-rotated" "log-auto-rotated" "log-socket-removed" "test: offline" "kernel-log-fallback" "kernel-log-separate"
    [ $fail -eq 0 ]
}

part_users() {
    img=$1
    fail=0
    out5=$(boot $img 2>&1 <<'EOS'
id
adduser bob secret
adduser 'evil:x:0:0::/:/bin/sh' x; adduser ../tmp/x; echo evil-count=$(grep -c '^evil' /etc/passwd)
echo 'staff:x:50:' >> /etc/group; adduser staff; echo staff-users=$(grep -c '^staff:' /etc/passwd)
su bob -c 'id; echo hi > ~/f; cat ~/f; touch /etc/x; ls /root; kill 1; chmod 600 ~/f'
ls -l /home/bob/f /bin/su
rm /etc/autologin
shutdown 0
EOS
)
    expect users "$out5" "uid=0(root) gid=0(root)" "adduser: bob uid=1001" "*adduser: bad name 'evil:x:0:0::/:/bin/sh'" \
        "*adduser: bad name '../tmp/x'" "evil-count=0" "*adduser: a group staff exists" "staff-users=0" "uid=1001(bob) gid=1001(bob)" "hi" \
        "touch: open /etc/x: Permission denied" "ls: opendir /root: Permission denied" \
        "kill: kill 1: Operation not permitted" "*-rw-------    1 bob      bob" "-rwsr-xr-x"
    out6=$(printf 'bob\nwrong\nbob\nsecret\nid\nexit\nroot\nshutdown 0\n' | boot $img 2>&1)
    expect login "$out6" "*Login incorrect" "uid=1001(bob)" "*trinix: shutdown"
    [ $fail -eq 0 ]
}

part_ctrlc() {
    img=$1
    fail=0
    out2=$(drive $img 2>&1 <<'EOS'
spin X 100000
?^X 1$
^C
?\^C
echo after-ctrl-c
i=0; while :; do i=$((i+1)); [ $i = 3 ] && echo loop-running; done
?^loop-running$
^C
echo "loop status $?"
if true; then echo unfinished
?^> $
^C
echo "pending status $?"
shutdown 0
EOS
)
    # ^C at a continuation prompt drops the whole unfinished command
    expect ctrl-c "$out2" "X 1" "^C" "after-ctrl-c" "loop-running" "loop status 130" "pending status 130"
    printf '%s\n' "$out2" | grep -q '^X 99999' && { echo "FAIL ctrl-c: spin was not stopped"; fail=1; }
    # ^C also ends a loop of builtins that the interactive shell runs itself
    [ $fail -eq 0 ]
}

part_vmcheck() {
    img=$1
    fail=0
    # vmcheck: freed frames are poisoned and checked when taken again, and a
    # pooled page table must come back all zero (uvm_free walks every
    # mapped page through uvm_next and pmap_next)
    outv=$(printf 'i=0; while [ $i -lt 40 ]; do /bin/true; i=$((i+1)); done; grep VmPages /proc/self/status; echo vm-ok\nshutdown 0\n' |
        timeout -k 5 300 out/trivm -B vmcheck -d $img out/bios.trx 2>&1)
    expect vmcheck "$outv" "*vmcheck: free frames poisoned" "VmPages:" "vm-ok" "*trinix: shutdown"
    printf '%s\n' "$outv" | grep -q "panic" && { echo "FAIL vmcheck: a panic"; fail=1; }
    [ $fail -eq 0 ]
}

parts="session shell hostpower powerloss repair single locks usock services syslog users ctrlc vmcheck"
pids=
launch() {   # launch NAME FUNCTION: FUNCTION on its own copy, its output in NAME.log
    name=$1; shift
    (
        img=$O/$name.img
        if copyimg $D $img; then
            "$@" $img > $O/$name.log 2>&1
            r=$?
        else
            echo "FAIL $name: cannot copy the test image" > $O/$name.log
            r=1
        fi
        echo $r > $O/$name.rc
        rm -f $img $img.new
    ) &
    pids="$pids $!"
}
trap 'kill $pids 2>/dev/null; wait $pids 2>/dev/null; rm -f $O/*.img $O/*.img.new' INT TERM
launch session part_session
launch shell part_shell
launch hostpower part_hostpower
launch powerloss part_powerloss
launch repair part_repair
launch single part_single
launch locks part_locks
launch usock part_usock
launch services part_services
launch syslog part_syslog
launch users part_users
launch ctrlc part_ctrlc
launch vmcheck part_vmcheck
for p in $pids; do wait $p; done
trap - INT TERM
for n in $parts; do
    [ -f $O/$n.log ] && cat $O/$n.log || echo "FAIL $n: no log"
    if [ ! -f $O/$n.rc ]; then
        echo "FAIL $n: no status"
        fail=1
    else
        read r < $O/$n.rc
        [ "$r" -eq 0 ] || fail=1
    fi
    rm -f $O/$n.img $O/$n.img.new
done
[ $fail -eq 0 ] && echo "ok   os (boot, files, pipes, faults, preemption, ^C, persistence, unix sockets, vmcheck)"
exit $fail
