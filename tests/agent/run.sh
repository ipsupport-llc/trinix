#!/bin/sh
# tests/agent/run.sh [trivm|riscv64] - suite agent (rv64agent on
# riscv64): agent(1), the package agent (pkg/src/agent/agent.ty), against
# a scripted OpenAI-style endpoint on the host (tests/agent/server.py)
# reached through the emulator's NIC. It is not in the base; pkg
# installs it from a copy of out/mirror the host serves. With -y it
# writes a C file with quotes, a tab and Cyrillic, reads a part of it,
# edits it, builds and runs it with sh, and prints the model's last
# answer; the host sees the tool results come back (Cyrillic both ways,
# a chunked answer read) and the directory's AGENTS.md in the
# instructions. Without -y it asks before each call but read (y, then
# a: all), reading tasks from its input until an empty line. Past three
# quarters of -c it drops older output; so it does when the endpoint
# says the context is exceeded, and asks again. In a jail of mkjail -n,
# pkg installs it there too and it does the same work. The guest keeps
# what needs trinix; the agent's own logic (models, config and profiles,
# key files, URLs, error outcomes, rounds, sessions, --log, effort and
# the Responses API) is checked on the host under CPython in seconds:
# tests/agent/logic.py and tests/agent/protocol.py, run at the end.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=agent; emu="-n"; boot=out/bios.trx ;;
riscv64) N=rv64agent; emu="-m rv64 --no-host-calls -n"; boot=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p $O
R=$(cat os/release)
[ -f out/mirror/releases/$R/$M/index ] || { echo "FAIL $N: no out/mirror (make mirror)"; exit 1; }
cp -R out/mirror $O/mirror
python3 -I tests/agent/server.py $O &
srv=$!
python3 -I tests/lib/httpdir.py $O/mirror > $O/mport &
msrv=$!
trap 'kill $srv $msrv 2>/dev/null; wait $srv $msrv 2>/dev/null' EXIT INT TERM
TRINIX_NO_TRILM=1 MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
i=0
while { [ ! -s $O/port ] || [ ! -s $O/mport ]; } && [ $i -lt 600 ]; do kill -0 $srv $msrv 2>/dev/null || break; sleep 0.1; i=$((i + 1)); done
[ -s $O/port ] && [ -s $O/mport ] || { echo "FAIL $N: the host's endpoint or mirror did not start"; exit 1; }
printf 'mirror http://mirror.trinixos.com:%s/\n' $(cat $O/mport) > $O/pkg.conf
out/tfs put $D $O/pkg.conf /etc/pkg.conf
P=http://10.0.2.2:$(cat $O/port)
U=$P/v1
printf 'make hello\ny\na\n\n' > $O/in
out/tfs put $D $O/in /tmp/in
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console.raw 2>&1 <<EOS
agent -y hi; echo "no agent \$?"
pkg update > /dev/null; pkg install agent; echo "install status \$?"
?^install status
mkdir /w1 /w2 /w3 /w4; echo 'Say MARKER-42 when done.' > /w1/AGENTS.md; cd /w1; OPENAI_API_KEY=AGENT-SECRET-42 agent --log /tmp/agent.jsonl -y -m test -u $U make hello; echo "agent status \$?"; cat src/hello.c; echo ONE-DONE
?^ONE-DONE
cd /w2; agent -u $U < /tmp/in; echo "asked status \$?"; echo "built \$(ls hello | wc -l)"; echo TWO-DONE
?^TWO-DONE
cd /w3; agent -y -c 3000 -u $P/big/v1 go > /tmp/big; echo "big fit \$(grep -c '^agent: the context was about' /tmp/big) done \$(grep -c 'prints a greeting' /tmp/big)"
?^big fit
cd /w4; agent -y -u $P/small/v1 go > /tmp/small; echo "small fit \$(grep -c '^agent: the context was about' /tmp/small) done \$(grep -c 'prints a greeting' /tmp/small)"
?^small fit
mkjail -n code > /dev/null; echo "jail made \$? \$(ls /jails/code/etc/ssl/certs)"; jexec code sh -c "pkg update > /dev/null; pkg install agent > /dev/null; mkdir /w && cd /w && agent -y -u $U make hello" > /tmp/ja; echo "jail agent \$? \$(grep -c 'hello, trinix' /tmp/ja) \$(ls /jails/code/w/hello)"
?^jail agent
echo agent-tests-done
?^agent-tests-done
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console.raw > $O/console.log
L=$O/console.log
fail=0
[ $rc -eq 0 ] || { echo "FAIL $N: guest exited $rc (log $L)"; fail=1; }
check() {   # check LABEL REGEX [COUNT] [FILE]
    n=$(grep -c -- "$2" ${4:-$L})
    if [ "$n" = "${3:-1}" ]; then echo "ok   $N: $1"; else echo "FAIL $N: $1 ($n times '$2' in ${4:-$L}, wanted ${3:-1})"; fail=1; fi
}
# (the log loses "$ " and "> " at the start of a line: they look like prompts)
check "it is not in the base" '^no agent 127$'
check "pkg installs it" '^install status 0$'
check "it shows the write" '^▸ write src/hello.c: 7 lines$' 2
check "and the read, without asking" '^▸ read src/hello.c 3-4$' 2
check "and the edit" '^  + trinix$' 2
check "and the command" '^▸ sh cc -o hello src/hello.c && ./hello$' 2
check "the built program runs, Cyrillic intact" '^  hello, trinix: привет$' 2
check "the model's last answer" '^Готово: hello.c prints a greeting.$' 2
check "the file has the quotes, the tab and the edit" '^	printf("hello, trinix: привет\\n");$'
check "-y: exit 0" '^agent status 0$'
check "without -y it asks" 'run it? \[y/n/a\]' 2
check "and reads tasks until an empty line" 'asked status 0$'
check "and does the work" '^built 1$'
check "the tool results reach the endpoint" '"content": "hello, trinix: привет\\n\[exit status 0\]"}$' 3 $O/log
check "mkjail -n gives a jail the TLS roots" '^jail made 0 ca-certificates.crt$'
check "AGENTS.md goes into the instructions" 'MARKER-42' 5 $O/system
check "past 3/4 of -c it drops older output" '^big fit 1 done 1$'
check "a context-exceeded 400 drops it and asks again" '^small fit 1 done 1$'
has() {     # has LABEL REGEX FILE: at least once
    if grep -q -- "$2" $3; then echo "ok   $N: $1"; else echo "FAIL $N: $1 (no '$2' in $3)"; fail=1; fi
}
has "read gives the lines asked for, numbered" '"3\\t{\\n4\\t\\tprintf(\\"hello, world' $O/tools
has "the instructions tell the model how to use the tools" 'copy old from it without the line numbers' $O/system
has "and what trinix has" 'Git is a package' $O/system
has "the instructions point to the programming guide" '/usr/share/doc/AGENTS\.md\. Read it before writing code\.' $O/system
has "the endpoint gets the dropped outputs as such" 'output was dropped to save context' $O/tools
check "in that jail it does the same work" '^jail agent 0 1 /jails/code/w/hello$'
out/tfs cat $D /tmp/agent.jsonl > $O/agent.jsonl
python3 -I tests/agent/logcheck.py $O/agent.jsonl 0 || fail=1
[ $fail -eq 0 ] || tail -40 $L
[ $fail -eq 0 ] && rm -rf $O $D
python3 -I tests/agent/pty.py "$M" || fail=1
python3 -I tests/agent/protocol.py || fail=1
python3 -I tests/agent/logic.py || fail=1
[ $fail -ne 0 ] || echo "ok   $N: the package, tasks with cc and make, context limits, jails; the logic on the host"
exit $fail
