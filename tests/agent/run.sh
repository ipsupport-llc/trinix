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
# says the context is exceeded, and asks again. A 401 shows the
# endpoint's message; a bad URL is refused; in a jail of mkjail -n, pkg
# installs it there too and it does the same work.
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
OPENAI_API_KEY=wrong agent --log /tmp/agent.jsonl -y -u $U hi; echo "http status \$?"; agent -u ftp://x/v1 hi; echo "bad url status \$?"
?^bad url status
agent -u $U -m list; echo "models status \$?"; OPENAI_API_KEY=wrong agent -u $U -m list; echo "models failed \$?"
?^models failed
mkdir -p /tmp/agent-home/.config/agent; printf '# settings\\nurl $U\\nmodel test\\ncontext 4096\\nkey wrong\\ntheme light\\n' > /tmp/agent-home/.config/agent/config; chmod 600 /tmp/agent-home/.config/agent/config
HOME=/tmp/agent-home OPENAI_API_KEY= agent -m list; echo "config file \$?"; HOME=/tmp/agent-home OPENAI_MODEL=tui OPENAI_API_KEY= agent -m list; echo "config env \$?"
?^config env
chmod 644 /tmp/agent-home/.config/agent/config; HOME=/tmp/agent-home OPENAI_API_KEY= agent -m list; echo "config unsafe \$?"
?^config unsafe
HOME=/tmp/agent-home OPENAI_API_KEY= agent -u $U -m finish -c 8192 hi; echo "unsafe override \$?"; chmod 600 /tmp/agent-home/.config/agent/config; HOME=/tmp/agent-home OPENAI_API_KEY= OPENAI_BASE_URL=http://127.0.0.1:1 OPENAI_MODEL=badjson AGENT_CONTEXT=10 agent -u $U -m finish -c 8192 hi; echo "cli override \$?"
mkdir -p /tmp/jhome/.config/agent
printf '{"profile":"one","theme":"light","profiles":{"one":{"url":"$U","model":"finish","context":8192},"two":{"url":"$P/echo/v1","model":"echo-model","context":4096}}}' > /tmp/jhome/.config/agent/config.json
chmod 600 /tmp/jhome/.config/agent/config.json
HOME=/tmp/jhome OPENAI_API_KEY= agent -P one -y hi; echo "json-one=\$?"
HOME=/tmp/jhome OPENAI_API_KEY= agent --profile two -y hi; echo "json-two=\$?"
HOME=/tmp/jhome OPENAI_API_KEY= agent -P missing -y hi; echo "json-missing=\$?"
printf '{broken' > /tmp/jhome/.config/agent/config.json
HOME=/tmp/jhome OPENAI_API_KEY= agent -y hi; echo "json-broken=\$?"
printf '{"profile":"one","profiles":{"one":{"url":"$U","model":"finish","key":"secret"}}}' > /tmp/jhome/.config/agent/config.json
chmod 644 /tmp/jhome/.config/agent/config.json
HOME=/tmp/jhome OPENAI_API_KEY= agent -y hi; echo "json-unsafe=\$?"
?^cli override
agent -y --log /tmp/agent.jsonl -u $U -m loop --rounds 3 go > /tmp/rounds 2>&1; echo "rounds status \$?"; grep -c "stopped after 3 rounds" /tmp/rounds; agent -y --log /tmp/agent.jsonl -u $U -m badjson hi; echo "json status \$?"; agent -y --log /tmp/agent.jsonl -u http://127.0.0.1:1 -m test hi; echo "network status \$?"
?^network status
agent -y -u $U -m effort-unset hi; agent -y -u $U -m effort-xhigh -e xhigh hi; agent -y -u $U -m reasoner -e high hi; echo "effort rejected \$?"; agent -y -u $U -m effort-none -e none hi; agent -e bad hi; echo "effort invalid \$?"
?^effort invalid
mkdir /responses; cd /responses; agent -y -a responses -e high -m reasoner -u $U --log /tmp/responses.jsonl go > /tmp/response-out; echo "responses status \$? done \$(grep -c 'prints a greeting' /tmp/response-out)"; agent -a bad hi; echo "api invalid \$?"
?^api invalid
mkdir /response-big /response-small; cd /response-big; agent -y -a responses -c 3000 -u $P/big/v1 go > /tmp/rbig; echo "responses big \$? fit \$(grep -c '^agent: the context was about' /tmp/rbig)"; cd /response-small; agent -y -a responses -u $P/small/v1 go > /tmp/rsmall; echo "responses small \$? fit \$(grep -c '^agent: the context was about' /tmp/rsmall)"
?^responses small
mkdir /session-work; cd /session-work; export HOME=/tmp/session-home; OPENAI_API_KEY=SESSION-SECRET agent -y -m session -u $U remember SESSION-MARKER; echo "session save \$?"; agent -r -y recall; echo "session resume \$?"; sid=\$(ls \$HOME/.local/share/agent/sessions | head -1 | sed 's/.json$//'); agent -r \$sid -y recall; echo "session id \$?"; ls -l \$HOME/.local/share/agent/sessions | grep '^-rw-------'; echo "session mode \$?"; grep -c SESSION-SECRET \$HOME/.local/share/agent/sessions/*; echo "session key \$?"
?^session key
mkdir /session-response; cd /session-response; agent -y -a responses -e high -m session -u $U remember SESSION-MARKER; agent -r -y recall; echo "response resume \$?"; mkdir /session-empty; cd /session-empty; agent -r -y hi; echo "session absent \$?"; agent -r ../bad -y hi; echo "session path \$?"
?^session path
sd=\$HOME/.local/share/agent/sessions; sample=\$(ls \$sd | head -1); i=1; while [ \$i -le 101 ]; do cp \$sd/\$sample \$sd/\$(printf '%010d-%032d.json' \$i \$i); i=\$((i+1)); done; agent -y -m finish -u $U hi > /dev/null; echo "session cap \$(ls \$sd | wc -l)"; echo session-tests-done
?^session-tests-done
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
check "it shows the write" 'write src/hello.c (7 lines)$' 2
check "and the read, without asking" '^read src/hello.c from line 3$' 2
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
check "a 401 shows the endpoint's message" '^agent: HTTP 401: Incorrect API key provided$' 2
check "models list marks the current model" '^1\. gpt-4.1-mini \*$'
check "models list is numbered" '^2\. test$' 2
check "models list exits" '^models status 0$'
check "models failure exits" '^models failed 4$'
check "config supplies model and URL" '^2\. test \*$'
check "environment overrides config" '^3\. tui \*$'
check "config file works" '^config file 0$'
check "config environment works" '^config env 0$'
check "unsafe key file refused" '^config unsafe 2$'
has "unsafe key diagnostic" 'refusing key in a file readable by others' $L
check "a URL that is not http(s) is refused" '^agent: ftp://x/v1: not an http:// or https:// URL$'
check "with status 2" '^bad url status 2$'
check "Responses tools and reasoning" '^responses status 0 done 1$'
check "API validation" '^api invalid 2$'
check "Responses context estimate" '^responses big 0 fit 1$'
check "Responses context retry" '^responses small 0 fit 1$'
check "session save" '^session save 0$'
check "directory resume" '^session resume 0$'
check "explicit resume" '^session id 0$'
check "session permissions" '^session mode 0$'
check "session has no key" '^session key 1$'
check "Responses resume" '^response resume 0$'
check "no session here: the latest one, and where" '^No session was started in this directory; resuming the latest, started in /session-response$'
check "and it runs" '^session absent 0$'
check "resume rejects paths" '^session path 2$'
check "session retention" '^session cap 100$'
check "effort payloads" '^effort checked$' 3
check "effort guidance" '^agent: HTTP 400: use /effort none, or /api responses for function tools with reasoning$'
check "effort rejection" '^effort rejected 4$'
check "effort validation" '^effort invalid 2$'
check "HTTP outcome" '^http status 4$'
check "rounds limit outcome" '^rounds status 3$'
check "--rounds sets the limit" '^1$' 
check "bad JSON response outcome" '^json status 4$'
check "network outcome" '^network status 4$'
check "CLI overrides config and environment" '^cli override 0$'
check "unsafe key cannot be bypassed by flags" '^unsafe override 2$'
check "a JSON profile works with -P" '^json-one=0$'
check "--profile switches the endpoint" '^json-two=0$'
check "an unknown profile exits" '^json-missing=2$'
check "malformed JSON exits" '^json-broken=2$'
check "a malformed JSON message says where" 'config\.json: expected a string at byte 1'
check "a world-readable JSON key is refused" '^json-unsafe=2$'
check "the JSON refusal says chmod 600" 'refusing key in a file readable by others; chmod 600 ~/.config/agent/config\.json'
grep -q '/echo/v1/chat/completions echo-model' $O/requests || { echo "FAIL $N: the profile switch reached /echo/v1 with echo-model"; fail=1; }
out/tfs cat $D /tmp/agent.jsonl > $O/agent.jsonl
python3 -I tests/agent/logcheck.py $O/agent.jsonl 0 3 4 || fail=1
out/tfs cat $D /tmp/responses.jsonl > $O/responses.jsonl
python3 -I tests/agent/logcheck.py $O/responses.jsonl 0 || fail=1
[ $fail -eq 0 ] || tail -40 $L
[ $fail -eq 0 ] && rm -rf $O $D
python3 -I tests/agent/pty.py "$M" || fail=1
python3 -I tests/agent/protocol.py || fail=1
[ $fail -ne 0 ] || echo "ok   $N: chat, Responses, effort and saved sessions"
exit $fail
