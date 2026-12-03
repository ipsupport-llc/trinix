#!/bin/sh
# tests/agent/run.sh [trivm|riscv64] - suite agent (rv64agent on
# riscv64): agent(1), os/bin/agent.ty, against a scripted OpenAI-style
# endpoint on the host (tests/agent/server.py) reached through the
# emulator's NIC. With -y it writes a C file with quotes, a tab and
# Cyrillic, edits it, builds and runs it with sh, and prints the
# model's last answer; the host sees the tool results come back
# (Cyrillic both ways, a chunked answer read). Without -y it asks before
# each call (y, then a: all), reading tasks from its input until an
# empty line; a 401 shows the endpoint's message; a bad URL is refused;
# in a jail of mkjail -n it does the same work, and the jail has the
# TLS roots.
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
python3 -I tests/agent/server.py $O &
srv=$!
trap 'kill $srv 2>/dev/null; wait $srv 2>/dev/null' EXIT INT TERM
TRINIX_NO_TRILM=1 MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
i=0
while [ ! -s $O/port ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
[ -s $O/port ] || { echo "FAIL $N: the host's endpoint did not start"; exit 1; }
U=http://10.0.2.2:$(cat $O/port)/v1
printf 'make hello\ny\na\n\n' > $O/in
out/tfs put $D $O/in /tmp/in
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console.raw 2>&1 <<EOS
mkdir /w1 /w2; cd /w1; agent -y -m test -u $U make hello; echo "agent status \$?"; cat src/hello.c; echo ONE-DONE
?^ONE-DONE
cd /w2; agent -u $U < /tmp/in; echo "asked status \$?"; echo "built \$(ls hello | wc -l)"; echo TWO-DONE
?^TWO-DONE
mkjail -n code > /dev/null; echo "jail made \$? \$(ls /jails/code/etc/ssl/certs)"; jexec code sh -c "mkdir /w && cd /w && agent -y -u $U make hello" > /tmp/ja; echo "jail agent \$? \$(grep -c 'hello, trinix' /tmp/ja) \$(ls /jails/code/w/hello)"
?^jail agent
OPENAI_API_KEY=wrong agent -y -u $U hi; agent -u ftp://x/v1 hi; echo "bad url status \$?"
?^bad url status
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
check "it shows the write" 'write src/hello.c (7 lines)$' 2
check "and the edit" '^  + trinix$' 2
check "and the command" '^cc -o hello src/hello.c && ./hello$' 2
check "the built program runs, Cyrillic intact" '^  hello, trinix: привет$' 2
check "the model's last answer" '^Готово: hello.c prints a greeting.$' 2
check "the file has the quotes, the tab and the edit" '^	printf("hello, trinix: привет\\n");$'
check "-y: exit 0" '^agent status 0$'
check "without -y it asks" 'run it? \[y/n/a\]' 2
check "and reads tasks until an empty line" 'asked status 0$'
check "and does the work" '^built 1$'
check "the tool results reach the endpoint" '"content": "hello, trinix: привет\\n\[exit status 0\]"}$' 3 $O/log
check "mkjail -n gives a jail the TLS roots" '^jail made 0 ca-certificates.crt$'
check "in that jail it does the same work" '^jail agent 0 1 /jails/code/w/hello$'
check "a 401 shows the endpoint's message" '^agent: HTTP 401: Incorrect API key provided$'
check "a URL that is not http(s) is refused" '^agent: ftp://x/v1: not an http:// or https:// URL$'
check "with status 2" '^bad url status 2$'
[ $fail -eq 0 ] || tail -40 $L
[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
