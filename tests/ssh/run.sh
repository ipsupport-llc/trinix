#!/bin/sh
# tests/ssh/run.sh - ssh into trinix from the host (ports/dropbear):
# dropbear started at boot (/etc/rc.d, enabled by tests/lib/rc.conf),
# the emulator forwarding a free host port to guest port 22, the host's
# own OpenSSH 10, scp and ssh-keygen. Key login as root (commands, exit
# status, stdin), an interactive shell on a pty (tests/ssh/ssh_pty.py:
# size and resize, line editing, ^C, top,
# vi, UTF-8), password login as user (SHA-512-crypt, checked against
# tests/lib/sha512crypt.py), SFTP and SCP both ways, and ssh and scp from trinix
# to itself and to a host sshd (the client, dbclient). Nothing leaves 127.0.0.1;
# the host's ssh config, agent and known_hosts are not used.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) O=out/test-ssh; emu="-c 2"; bios=out/bios.trx ;;
riscv64) O=out/test-rv64ssh; emu="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
O=${TEST_SSH_OUT:-$O}
case $O in /*) D=$O.img ;; *) D=$PWD/$O.img ;; esac
rm -rf $O
mkdir -p $O
fail=0
ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fail=1; }

python3 -I tests/lib/sha512crypt.py --selftest > /dev/null || bad "host SHA-512-crypt self-test"
ssh-keygen -q -t ed25519 -N '' -C test -f $O/id || exit 1
PW=tern4ry-pass
HASH=$(python3 -I tests/lib/sha512crypt.py "$PW" saltsaltsaltsalt)
MACHINE=$M sh os/mkdisk.sh $D > /dev/null || exit 1
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs put $D tests/lib/rc.conf /etc/rc.conf     # httpd and dropbear on (/etc/rc.d)
printf 'root::0:0:root:/root:/bin/sh\nuser:%s:1000:1000:trinix user:/home/user:/bin/sh\n' "$HASH" > $O/passwd
out/tfs put $D $O/passwd /etc/passwd
out/tfs mkdir $D /root/.ssh
out/tfs put $D $O/id.pub /root/.ssh/authorized_keys
out/tfs chmod $D 700 /root/.ssh
out/tfs chmod $D 600 /root/.ssh/authorized_keys
# Send a file successfully, then fail as the SSH subprocess exits.
printf '%s\n' '#!/bin/sh' 'sh -c "$3"; exit 7' > "$O/scp-failing-ssh"
out/tfs put "$D" "$O/scp-failing-ssh" /tmp/scp-failing-ssh
out/tfs chmod "$D" 755 /tmp/scp-failing-ssh
OPTS="-F /dev/null -o IdentitiesOnly=yes -o IdentityAgent=none -o StrictHostKeyChecking=no -o UserKnownHostsFile=$O/known_hosts -o LogLevel=ERROR -o ConnectTimeout=120"
SSH_WAIT=300                                    # a wait of ssh_pty.py, for a loaded host
export SSH_WAIT

# the guest: wait until dropbear listens, then until the host is done
printf '%s\n' 'i=0; while [ "$i" -lt 300 ]; do if netstat | grep -q "[*]:22 "; then echo SSHD""-READY; break; fi; sleep 1; i=$((i+1)); done' \
    '?^SSHD-READY' '?^SSH-TESTS-DONE' 'shutdown 0' |
    TRIVM_FORWARDS=$O/fwd timeout 900 python3 -I tests/lib/drive.py -t 800 -- out/trivm $emu -n -N 0:22 -d $D $bios > $O/console.log 2>&1 &
guest=$!
# the emulator picks the host port for -N 0:22 and writes it to $O/fwd
i=0
while [ ! -s $O/fwd ] && [ $i -lt 600 ] && kill -0 $guest 2>/dev/null; do sleep 0.1; i=$((i + 1)); done
read PORT g < $O/fwd || { echo "FAIL ssh: no port forward (console $O/console.log)"; kill $guest 2>/dev/null; exit 1; }
SSH="ssh $OPTS -i $O/id -p $PORT"
export SSH
i=0
while ! grep -q "^SSHD-READY" $O/console.log 2>/dev/null; do
    sleep 1; i=$((i + 1))
    if [ $i -ge 300 ] || ! kill -0 $guest 2>/dev/null; then
        echo "FAIL dropbear did not start (console $O/console.log)"
        kill "$guest" 2>/dev/null
        exit 1
    fi
done
ms() { python3 -I -c 'import time; print(time.monotonic_ns() // 1_000_000)'; }

# Time login through the exec channel and verify the KEX in the debug log.
check_kex() {
    expected=$1
    shift
    log=$O/$expected.log
    t0=$(ms)
    got=$(LC_ALL=C timeout 120 ssh -v $OPTS -i "$O/id" -p "$PORT" "$@" \
        root@127.0.0.1 'echo hi from $(uname -n); id' 2>"$log")
    rc=$?
    t1=$(ms)
    if [ "$rc" -eq 0 ] &&
        printf '%s\n' "$got" | grep -q "^hi from trinix" &&
        printf '%s\n' "$got" | grep -q "uid=0(root)" &&
        tr -d '\r' < "$log" | grep -Fxq "debug1: kex: algorithm: $expected" &&   # ssh -v ends its lines with CR LF
        ! grep -qi 'not using a post-quantum key exchange' "$log"; then
        ok "$expected key login, a command ($((t1 - t0)) ms with the handshake)"
    else
        bad "$expected key login (log $log; rc=$rc; got: $(printf %s "$got" | tr "\n" "|" | cut -c1-160))"
        tail -15 "$log"
    fi
}

# what the host's OpenSSH can do decides what is checked: ML-KEM from 9.9,
# sntrup761 under its @openssh.com name before 9.9 (dropbear has both)
HOSTKEX=$(ssh -Q kex 2>/dev/null)
has_kex() { printf '%s\n' "$HOSTKEX" | grep -Fxq "$1"; }
if has_kex mlkem768x25519-sha256; then
    check_kex mlkem768x25519-sha256
else
    echo "     skip mlkem768x25519-sha256: the host's ssh ($(ssh -V 2>&1)) lacks it"
fi
for k in sntrup761x25519-sha512 sntrup761x25519-sha512@openssh.com; do
    if has_kex $k; then check_kex $k -o KexAlgorithms=$k; break; fi
done
# One connection for what follows (ControlMaster): a handshake with a
# post-quantum key exchange is the slow part on the emulated machine.
# The key exchange checks above make their own connections, and so do
# the password logins below (they must authenticate afresh).
CM=$O/cm
timeout 120 ssh $OPTS -i "$O/id" -p "$PORT" -o ControlMaster=yes -o ControlPath=$CM -o ControlPersist=yes -fN root@127.0.0.1 \
    || bad "the shared connection (ControlMaster)"
MUX="-o ControlPath=$CM"
trap 'ssh $MUX -O exit root@127.0.0.1 > /dev/null 2>&1' EXIT   # no master left behind, whatever happens
SSH="ssh $OPTS $MUX -i $O/id -p $PORT"
export SSH
timeout 120 $SSH root@127.0.0.1 'exit 7' > /dev/null 2>&1
[ $? -eq 7 ] && ok "exit status" || bad "exit status"
got=$(printf 'line one\nline two\n' | timeout 120 $SSH root@127.0.0.1 'wc -l' 2>&1)
[ "$(echo $got)" = "2" ] && ok "stdin to a command" || bad "stdin: $got"
got=$(timeout 120 $SSH root@127.0.0.1 'ttyinfo -p' 2>&1)
echo "$got" | grep -q "^pair: ok" && ok "pty pair in trinix (echo, UTF-8, ^C, hangup)" || bad "pty pair: $got"
got=$(timeout 120 $SSH root@127.0.0.1 "crypttest '$PW' '\$6\$saltsaltsaltsalt'" 2>&1)
insns=$(echo "$got" | sed -n 's/^crypttest: \(.*\) instructions/\1/p')
echo "$got" | grep -qF "$HASH" && ok "libc crypt() = host SHA-512-crypt${insns:+ ($insns instructions)}" \
    || bad "crypt: $got vs $HASH"

# the client inside trinix (dbclient, also /bin/ssh): a key of its own,
# then ssh and scp from trinix to its own dropbear
got=$(timeout 300 $SSH root@127.0.0.1 'dropbearkey -t ed25519 -f /root/.ssh/id_dropbear > /dev/null 2>&1 &&
    dropbearkey -y -f /root/.ssh/id_dropbear | grep "^ssh-" >> /root/.ssh/authorized_keys &&
    ssh -y root@127.0.0.1 "echo inner \$(whoami)" && echo hop > /tmp/hop.txt &&
    scp -q /tmp/hop.txt root@127.0.0.1:/tmp/hop2.txt &&
    scp -q root@127.0.0.1:/tmp/hop2.txt /tmp/hop3.txt &&
    cmp /tmp/hop.txt /tmp/hop3.txt' 2>&1)
[ $? -eq 0 ] && echo "$got" | grep -q "^inner root" \
    && ok "ssh and scp from trinix to itself (dbclient)" || bad "ssh from trinix: $got"

timeout 120 $SSH root@127.0.0.1 'cd /tmp && echo dash > ./-r &&
    scp -- -r scp-local && cmp ./-r scp-local' > "$O/scp-local.log" 2>&1 \
    && ok "local scp passes a dash-prefixed path to cp" \
    || { bad "local scp"; cat "$O/scp-local.log"; }

timeout 120 $SSH root@127.0.0.1 'mkdir /tmp/scp-mixed || exit
    scp -S /tmp/scp-failing-ssh root@mock:/tmp/hop.txt /tmp/hop2.txt /tmp/scp-mixed
    test "$?" -eq 1 &&
    cmp /tmp/hop.txt /tmp/scp-mixed/hop.txt &&
    cmp /tmp/hop2.txt /tmp/scp-mixed/hop2.txt' > "$O/scp-mixed.log" 2>&1 \
    && ok "scp retains the SSH exit status when a local source follows a remote source" \
    || { bad "mixed scp sources"; cat "$O/scp-mixed.log"; }

if command -v sshd > /dev/null 2>&1 || [ -x /usr/sbin/sshd ] || [ -x /sbin/sshd ]; then
    timeout 550 python3 -I tests/ssh/scp_host.py "$O" $SSH root@127.0.0.1 > "$O/scp_host.log" 2>&1 \
        && ok "scp from trinix to the host and back (dbclient, binary file)" \
        || { bad "guest-to-host scp (logs $O/scp_host.log and $O/sshd.log)"; cat "$O/scp_host.log"; }
else
    echo "     skip scp from trinix to the host: the host has no sshd (guest-to-guest scp above covers dbclient)"
fi

# an interactive shell on a pty
cat > $O/pty.txt <<EOF
?# $
>TTYINFO_MODES=1 ttyinfo\r
?ttyinfo: tty=/dev/pts/[0-9] rows=24 cols=80
>echo hellx\x7fo wor\x01X\x05ld\r
?Xecho hello world
?command not found
>echo привет, мир\r
?^привет, мир
>TERM=xterm screen -q sh -c 'echo в скрине: при""вет; sleep 3'\r
?в скрине: привет
?# $
>sh -c 'echo start""ed; sleep 100'\r
?^started
>\x03
?# $
>echo after-ctrl-c\r
?^after-ctrl-c
>ttyinfo -w\r
?waiting for SIGWINCH
!size 30 100
?rows=30 cols=100
>top\r
?PID
>q
?# $
>vi /tmp/v.txt\r
?(~[^~]*){15}
>ihello from vi
>\e
>:wq\r
?# $
>cat /tmp/v.txt\r
?^hello from vi
>who\r
?^root +pts/[0-9]+ .*\(.+\)$
>passwd\r
?New password:
>root-$PW\r
?Retype new password:
>root-$PW\r
?# $
>exit\r
!end
EOF
t0=$(ms)
timeout 300 python3 -I tests/ssh/ssh_pty.py $O/pty.txt -- $SSH -tt root@127.0.0.1 > $O/pty.log 2>&1
rc=$?
t1=$(ms)
[ $rc -eq 0 ] && ok "interactive shell: size, resize, line editing, UTF-8 (also through screen), ^C, top, vi, who, passwd ($((t1 - t0)) ms)" \
    || { bad "interactive shell (log $O/pty.log)"; tail -5 $O/pty.log; }
# its login record (who showed it above) is dead once it ended: dropbear
# writes that as the session closes, which may be a moment after ssh exits
got=$(timeout 120 $SSH root@127.0.0.1 'i=0; while who | grep -q pts/ && [ $i -lt 30 ]; do sleep 1; i=$((i + 1)); done
    echo "live $(who | grep -c pts/) dead $(who -d | grep -c pts/)"' 2>&1)
echo "$got" | grep -Eq "^live 0 dead [1-9]" && ok "who: the ended pty session's record is dead" || bad "who after the pty session: $got"

# password login as root, with the password passwd set in the session above
cat > $O/pwroot.txt <<EOF
?assword:
>root-$PW\r
?# $
>id\r
?uid=0\\(root\\)
>exit\r
!end
EOF
timeout 300 python3 -I tests/ssh/ssh_pty.py $O/pwroot.txt -- ssh $OPTS -o PubkeyAuthentication=no \
    -o PreferredAuthentications=password -o NumberOfPasswordPrompts=1 -p $PORT -tt root@127.0.0.1 > $O/pwroot.log 2>&1
rc=$?
timeout 120 $SSH root@127.0.0.1 'grep "^root:" /etc/shadow' > $O/root-passwd.txt 2>&1
[ $rc -eq 0 ] && grep -q '^root:\$6\$[./0-9A-Za-z]\{16\}\$[./0-9A-Za-z]\{86\}:' $O/root-passwd.txt \
    && ok "passwd in an ssh session, then password login as root" \
    || { bad "root password (logs $O/pwroot.log, $O/root-passwd.txt)"; tail -5 $O/pwroot.log; }

# password login as user (no key offered)
cat > $O/pw.txt <<EOF
?assword:
>wrong\r
?assword:
>$PW\r
?\\$ $
>id\r
?uid=1000\\(user\\)
>exit\r
!end
EOF
t0=$(ms)
timeout 300 python3 -I tests/ssh/ssh_pty.py $O/pw.txt -- ssh $OPTS -o PubkeyAuthentication=no \
    -o PreferredAuthentications=password -o NumberOfPasswordPrompts=2 -p $PORT -tt user@127.0.0.1 > $O/pw.log 2>&1
rc=$?
t1=$(ms)
[ $rc -eq 0 ] && ok "password login as user, a wrong one refused first ($((t1 - t0)) ms)" \
    || { bad "password login (log $O/pw.log)"; tail -5 $O/pw.log; }

# SCP both ways over the original protocol.
version=$(ssh -V 2>&1 | sed -n 's/^OpenSSH_\([0-9][0-9]*\)\..*/\1/p')
legacy=
if [ "${version:-0}" -ge 9 ]; then legacy=-O; fi
python3 -I -c 'import random; r = random.Random(7); print("\n".join("line %d %s" % (i, r.random()) for i in range(1500)))' > $O/up.txt
timeout 300 scp $legacy $OPTS $MUX -i $O/id -P $PORT -q $O/up.txt root@127.0.0.1:/tmp/up.txt > $O/scp.log 2>&1 &&
timeout 300 scp $legacy $OPTS $MUX -i $O/id -P $PORT -q root@127.0.0.1:/tmp/up.txt $O/down.txt >> $O/scp.log 2>&1 &&
cmp -s $O/up.txt $O/down.txt && ok "legacy scp up and down ($(wc -c < $O/up.txt | tr -d ' ') bytes)" \
    || { bad "scp"; cat $O/scp.log; }

if ! command -v sftp >/dev/null 2>&1; then
    echo "     skip SFTP and default scp: the host's OpenSSH has no sftp client"
else
    # Include every octet and span multiple SFTP read and write requests.
    python3 -I -c 'import sys; sys.stdout.buffer.write(bytes(range(256)) * 257)' > "$O/sftp.in"
    timeout 120 scp $legacy $OPTS $MUX -i "$O/id" -P "$PORT" -q "$O/sftp.in" root@127.0.0.1:/tmp/sftp-legacy \
        > "$O/sftp-legacy.log" 2>&1 || { bad "legacy SCP binary fixture"; cat "$O/sftp-legacy.log"; }
    cat > "$O/sftp.batch" <<EOF
mkdir /tmp/sftp-test
put "$O/sftp.in" /tmp/sftp-test/upload
rename /tmp/sftp-test/upload /tmp/sftp-test/renamed
chmod 640 /tmp/sftp-test/renamed
ls -l /tmp/sftp-test
symlink renamed /tmp/sftp-test/link
get /tmp/sftp-test/link "$O/sftp.out"
EOF
    if timeout 300 sftp -b "$O/sftp.batch" $OPTS $MUX -i "$O/id" -P "$PORT" root@127.0.0.1 > "$O/sftp.log" 2>&1 &&
        grep -Eq '^-rw-r----- .*[ /]renamed$' "$O/sftp.log" &&
        cmp -s "$O/sftp.in" "$O/sftp.out" &&
        timeout 120 $SSH root@127.0.0.1 'test "$(readlink /tmp/sftp-test/link)" = renamed &&
             cmp /tmp/sftp-test/renamed /tmp/sftp-legacy'; then
        printf '%s\n' 'rm /tmp/sftp-test/link' 'rm /tmp/sftp-test/renamed' 'rmdir /tmp/sftp-test' > "$O/sftp.rm"
        timeout 120 sftp -b "$O/sftp.rm" $OPTS $MUX -i "$O/id" -P "$PORT" root@127.0.0.1 >> "$O/sftp.log" 2>&1 &&
        timeout 120 $SSH root@127.0.0.1 'test ! -e /tmp/sftp-test' &&
            ok "sftp batch: put, get, ls, mkdir, rename, chmod, symlink, rm (binary file matches SCP)" \
            || { bad "sftp cleanup"; cat "$O/sftp.log"; }
    else
        bad "sftp batch"
        cat "$O/sftp.log"
    fi

    if [ "${version:-0}" -ge 9 ]; then
        timeout 120 scp $OPTS $MUX -i "$O/id" -P "$PORT" -q "$O/sftp.in" root@127.0.0.1:/tmp/scp-sftp &&
        timeout 120 scp $OPTS $MUX -i "$O/id" -P "$PORT" -q root@127.0.0.1:/tmp/scp-sftp "$O/scp-sftp.out" &&
        cmp -s "$O/sftp.in" "$O/scp-sftp.out" &&
        timeout 120 $SSH root@127.0.0.1 'cmp /tmp/scp-sftp /tmp/sftp-legacy' \
            && ok "host scp defaults to SFTP (binary file up and down)" || bad "host scp with SFTP"
    else
        echo "     skip default scp over SFTP: requires host OpenSSH 9 or newer"
    fi
fi

if ! timeout 120 $SSH root@127.0.0.1 'echo SSH-TESTS""-DONE > /dev/console' > /dev/null 2>&1; then
    bad "could not signal the guest to shut down"
    kill "$guest" 2>/dev/null
fi
ssh $MUX -O exit root@127.0.0.1 > /dev/null 2>&1
wait $guest
grep -q "trinix: shutdown" $O/console.log || bad "guest shutdown (console $O/console.log)"
[ $fail -eq 0 ] && rm -rf $O && rm -f $D
exit $fail
