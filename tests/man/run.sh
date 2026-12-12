#!/bin/sh
# tests/man/run.sh - suite man: the manual (man(1), man(7)).
# On the host: every page has the fixed shape (shape.py, over man/ and
# the ports' pages converted into out/man); troff2md ends at an escape
# that is never closed and refuses a page name that is a path. Then for
# each machine, on a
# new disk: every command in /bin, /sbin, /usr/libexec and /pkg/bin has a page
# (commands.py), and inside trinix man finds pages by file, by a name
# of a NAME line, by section, in a package and through MANPATH; man -k
# and man -f search the NAME lines; through a pipe the page comes out
# laid out by mdv (70 NAMEs, 70 pages), and on the console it is paged
# until q.
cd "$(dirname "$0")/../.."
O=out/test-man${SUITE_MACHINES:+-$(echo $SUITE_MACHINES | tr " " -)}
mkdir -p $O
fail=0
python3 -I tests/man/shape.py man out/man || fail=1

# troff2md: an escape without its end (\f[, \[, \*[, \N', \h') takes the
# rest of the line; a .TH name with a / is refused, not written
T=$O/t2m
rm -rf $T; mkdir -p $T/out
printf '.TH BAD 1\n.SH NAME\nbad \\- a page with escapes that never end \\f[CR\n.SH DESCRIPTION\none \\[bu two \\*[x three \\N%s65 four \\h%s1\n' "'" "'" > $T/bad.1
printf '.TH ../../ESC 1\n.SH NAME\nesc \\- a page that names a path\n' > $T/esc.1
printf '## STANDARDS\n\nA test page.\n' > $T/bad.1.trinix.md; cp $T/bad.1.trinix.md $T/esc.1.trinix.md
if timeout 60 python3 -I man/troff2md.py $T/out $T/bad.1 > $T/bad.log 2>&1 && grep -q '^bad - a page' $T/out/man1/bad.md; then
    echo "ok   man: troff2md ends at an unclosed escape"
else echo "FAIL man: troff2md on an unclosed escape ($T/bad.log)"; fail=1; fi
if ! timeout 60 python3 -I man/troff2md.py $T/out $T/esc.1 > $T/esc.log 2>&1 && grep -q 'no plain file name' $T/esc.log &&
    [ ! -e $T/esc.md ] && [ ! -e $O/esc.md ]; then
    echo "ok   man: troff2md refuses a .TH name with a path"
else echo "FAIL man: troff2md wrote a .TH name with a path ($T/esc.log)"; fail=1; fi
[ -f out/man/man1/bzip2.md ] || { echo "FAIL man: no out/man (make buildworld)"; exit 1; }

expect() {   # expect LOG REGEX: a line of the console log matches
    if python3 -I -c 'import re, sys; sys.stdout.write(re.sub(r"\x1b\[[0-9;?]*[A-Za-z]|\r", "", open(sys.argv[1], errors="replace").read()))' "$1" |
        grep -q -- "$2"; then echo "ok   $3"
    else echo "FAIL $3: no line /$2/ in $1"; fail=1; fi
}

for machine in ${SUITE_MACHINES:-trivm riscv64}; do   # run-all: man and rv64man
    case $machine in
    trivm) flags=; bios=out/bios.trx; x=trx; o=out/os ;;
    riscv64) flags="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf; x=elf; o=out/riscv64 ;;
    esac
    [ -f $o/bin/man.$x ] || { echo "FAIL man on $machine: no $o/bin/man.$x (make buildworld TARGET=$machine)"; fail=1; continue; }
    img=out/test-man-$machine.img
    L=$O/$machine.console
    trap 'rm -f "$img" "$img.new"' EXIT
    MACHINE=$machine sh os/mkdisk.sh $img > $O/$machine.disk.log 2>&1 ||
        { echo "FAIL man on $machine: mkdisk.sh"; cat $O/$machine.disk.log; fail=1; continue; }
    out/tfs put $img tests/lib/autologin /etc/autologin
    python3 -I tests/man/commands.py $img man out/man || fail=1
    pkgs=0
    out/tfs ls $img /pkg/share/man/man1 2>/dev/null | grep -q ' kilo.md$' && pkgs=1
    timeout 600 python3 -I tests/lib/drive.py -t 240 -- out/trivm $flags -q -d $img $bios > $L 2>&1 <<'EOS'
echo READY
?^READY
man -w man
man -w 7 man
man -w make
man -w kilo
man -f make
man -k block-sorting
man nosuch; echo "nosuch status $?"
man 2 man; echo "section status $?"
mkdir -p /tmp/mp/man1; printf '# FOO(1)\n\n## NAME\n\nfoo - a page of my own\n' > /tmp/mp/man1/foo.md
MANPATH=/tmp/mp man -w foo; echo "manpath status $?"
man man | head -12
set --; i=0; while [ $i -lt 70 ]; do set -- "$@" unlink; i=$((i+1)); done; echo "pages $(man "$@" | grep -c '^UNLINK(1)$') status $?"
time man -k zzzz
man man
?man1/man\.md +[0-9]+%
q
echo "after the pager"
?^after the pager
shutdown 0
EOS
    rc=$?
    expect $L '^/usr/share/man/man1/man.md$' "$machine: man -w man"
    expect $L '^/usr/share/man/man7/man.md$' "$machine: a section, man -w 7 man"
    expect $L '^/usr/share/man/man1/pdpmake.md$' "$machine: a name from a NAME line (make: pdpmake)"
    if [ $pkgs = 1 ]; then expect $L '^/pkg/share/man/man1/kilo.md$' "$machine: a package's page (kilo)"
    else echo "skip $machine: no default packages on the disk (make mirror TARGET=$machine)"; fi
    expect $L '^pdpmake, make(1) - public domain POSIX make$' "$machine: man -f"
    expect $L '^bzip2, bunzip2, bzcat, bzip2recover(1) - a block-sorting' "$machine: man -k"
    expect $L '^No manual entry for nosuch' "$machine: no page"
    expect $L '^nosuch status 1$' "$machine: no page, status 1"
    expect $L '^No entry for man in section 2 of the manual' "$machine: no page in that section"
    expect $L '^/tmp/mp/man1/foo.md$' "$machine: MANPATH"
    expect $L '^MAN(1)$' "$machine: the page laid out through a pipe"
    expect $L '^pages 70 status 0$' "$machine: man with 70 NAMEs shows 70 pages"
    expect $L '^man - show a page of the manual$' "$machine: its NAME line"
    expect $L 'man1/man\.md  *[0-9][0-9]*%' "$machine: the pager's status line on the console"
    expect $L '^after the pager$' "$machine: the pager on the console, q"
    grep -a 'real' $L | head -1 | sed "s/^/     $machine: man -k over every page: /"
    [ $rc -eq 0 ] || { echo "FAIL man on $machine: exit $rc (console $L)"; fail=1; }
    rm -f "$img" "$img.new"
    trap - EXIT
done
exit $fail
