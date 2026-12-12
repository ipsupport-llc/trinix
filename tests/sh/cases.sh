# Run in an empty directory. Diagnostics are checked via command status.
sh_under_test=$1

"$sh_under_test" -c 'printf "argv <%s> <%s>\n" "$0" "$1"' label arg
fn() { printf 'function <%s> <%s>\n' "${0##*/}" "$1"; shift; echo "left=$#"; }
fn a b

unset sh_test_local sh_test_exported
sh_test_local=private
"$sh_under_test" -c 'echo "child-local=<$sh_test_local>"'
export sh_test_exported=public
"$sh_under_test" -c 'echo "child-export=<$sh_test_exported>"'
sh_test_local=temporary echo prefix
echo "local-after=<$sh_test_local>"
sh_test_local=temporary "$sh_under_test" -c 'echo "child-prefix=<$sh_test_local>"'
echo "local-after-child=<$sh_test_local>"
"$sh_under_test" -c 'readonly r=one; r=two; echo unexpected' 2>/dev/null
case $? in 0) echo "readonly-status=bad";; *) echo "readonly-status=ok";; esac

set -- a b
set --
echo "clear=$#"
set -- a b c d e f g h i j
echo "ten=${10}"
false
previous=$?
echo "previous=$previous"
value=$("$sh_under_test" -c 'exit 9')
echo "substitution=$?"
set -- 'a b' c ''
set -- pre"$@"post
printf 'at %s\n' "$#"
printf 'field <%s>\n' "$@"
set --
set -- "$@"
echo "empty-at=$#"
IFS=:
v=a::b:
set -- $v
echo "ifs-count=$#"
printf 'ifs <%s>\n' "$@"
set -- a b
printf 'joined <%s>\n' "$*"
unset IFS
v=src/bin/sh.c
printf '%s\n' "${v#*/}" "${v##*/}" "${v%.*}" "${v%%/*}"
printf 'nested <%s>\n' "$(printf %s ')')"
printf 'octal <\101\102\60> <%b> <%b>\n' 'x\0101y\ty' 'r\\s'
printf '<%b>' 'kept\cdropped'; printf ' format \\\n'

"$sh_under_test" -ec 'false && true; ! true; echo survived'
"$sh_under_test" -ec '{ false && true; }; echo brace-survived'
"$sh_under_test" -ec 'false | true; echo pipe-survived'
"$sh_under_test" -ec 'true && false; echo unexpected'
echo "and-status=$?"
"$sh_under_test" -ec 'true | false; echo unexpected'
echo "pipe-status=$?"
"$sh_under_test" -c 'unset needed; : "${needed:?required}"; echo unexpected' 2>/dev/null
echo "required-status=$?"
"$sh_under_test" -uc 'unset needed; echo "$needed"; echo unexpected' 2>/dev/null
echo "unset-status=$?"
"$sh_under_test" -nc 'echo unexpected'
echo "dry-run-status=$?"

"$sh_under_test" -c 'exec >out; echo permanent'
cat out
{ echo nested; : 3>&1; echo after-fd; } >out
cat out
: 3>out
echo unexpected 2>/dev/null >&3 || echo restored
"$sh_under_test" -c ': 2>&nonnumeric' 2>/dev/null || echo bad-fd
printf 'a\n' >out
read line <>out
echo "inout=$line"
cat <<-END
	strip tabs
	END
cat <<'Q"'
literal $v
Q"
{
    : >out >out >out >out >out >out >out >out >out >out >out >out >out >out >out >out >out
    echo restored-after-many
}
rm -f out
wait 99999
echo "wait-status=$?"

touch 'a.txt' '*.txt'
printf 'glob <%s>\n' "*"*.txt
set -f
printf 'noglob <%s>\n' *.txt
set +f
rm -f 'a.txt' '*.txt'

unset sh_test_exec
"$sh_under_test" -c 'sh_test_exec=to-exec exec "$0" -c "echo exec-env=\$sh_test_exec"' "$sh_under_test"
"$sh_under_test" -ec 'x=$(false; echo hi); echo "subst-e=<$x>"'
echo "subst-e-status=$?"
set -- a b
IFS=
for x in $*; do echo "star-empty-ifs [$x]"; done
IFS=' 	
'
true 3>fd3out
( : >&3 ) 2>/dev/null && echo "fd3-left-open" || echo "fd3-closed"
rm -f fd3out
"$sh_under_test" -c 'readonly r=1; r=2 true; echo after-readonly' 2>/dev/null
echo "readonly-prefix-status=$?"
"$sh_under_test" -c 'set -u; echo "bang=$!"' 2>/dev/null
echo "unset-bang-status=$?"
"$sh_under_test" -c 'echo "bang-default=${!:-none}"'
"$sh_under_test" -c '(exit 3) & p=$!; set -m; sleep 1; wait $p; echo "wait-before-m=$?"' 2>/dev/null
# an empty case item: POSIX's compound_list is optional before ;; and esac
for v in a b c; do case $v in a) ;; b) echo "empty-case-b";; c)
esac; done; echo "empty-case=$?"
