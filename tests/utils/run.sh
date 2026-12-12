#!/bin/sh
# tests/utils/run.sh [trivm|riscv64] - the POSIX utilities of tier 1 in
# trinix: the packages awk, diff and patch (on every new disk) and, in
# the base, pr, stty, getconf and who.
#
# - awk runs tests/utils/awk.sh (fields, printf, regular expressions,
#   arrays, functions, getline, pipes, Cyrillic text), pr runs
#   tests/utils/pr.sh and diff tests/utils/diff.sh (every format, -b,
#   -i and -w on Cyrillic, Greek and Latin-1 text, binary files, a
#   missing newline, a larger pair, directories with -r, -N, -q, -N of a
#   directory and a file, a context near LONG_MAX); every line must be
#   what the same sources print built by the host's cc (ports/awk;
#   os/bin/pr.c; pkg/src/diff with os/lib/wctype.c). awk's sqrt, log,
#   exp and pow warn on a domain or range error as the host's libm
#   makes it warn; [[:alpha:]] is ASCII. pr -t -F ends each page with a
#   form feed and refuses huge widths and gaps.
# - patch takes diff's normal, -c and -u output back to the new file
#   (and -R to the old), ed its -e script (lone dots too); trinix's
#   diff -u applies with the host's patch and the host's diff -u with
#   trinix's patch; diff -ruN and patch -p1; the larger pair both ways;
#   patch refuses a file name with .. after -p, or an absolute one.
# - stty sets modes and characters that stty -a shows, and -g restores
#   them; it refuses -cs8, -tab3 and a negative field in -g's form; getconf answers names; who shows the console's login, and
#   after `init 1` ended that session, its record as dead.
# - tests/utils/calls.sh: grep -w and sed with \< and \>, mkfifo and
#   mknod, flock, chroot, nice and renice, and cron's month field (a job
#   for this month runs, one for the month before does not).
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=utils; emu=""; boot=out/bios.trx; bits=9 ;;
riscv64) N=rv64utils; emu="-m rv64 --no-host-calls"; boot=out/riscv64/bios.elf; bits=8 ;;
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
R=$(cat os/release)
[ -f out/mirror/releases/$R/$M/index ] || { echo "FAIL $N: no out/mirror for $M (make mirror): awk, diff and patch are packages"; exit 1; }
rm -rf $O $D
mkdir -p $O/bin $O/root
fail=0
ok() { echo "ok   $N: $1"; }
bad() { echo "FAIL $N: $1"; fail=1; }

# the host's builds of the same sources: the oracles
CC=${CC:-cc}
$CC -O1 -w -o $O/bin/awk ports/awk/awkgram.tab.c ports/awk/b.c ports/awk/lex.c ports/awk/lib.c ports/awk/main.c \
    ports/awk/math.c ports/awk/parse.c ports/awk/proctab.c ports/awk/run.c ports/awk/tran.c -lm 2> $O/cc.log &&
$CC -O1 -w -o $O/bin/pr os/bin/pr.c 2>> $O/cc.log &&
mkdir -p $O/inc && cp os/include/wctype.h $O/inc/ &&     # libc's case tables, not the host's
$CC -O1 -w -I $O/inc -o $O/bin/diff pkg/src/diff/*.c os/lib/wctype.c 2>> $O/cc.log || { echo "FAIL $N: host cc (log $O/cc.log)"; exit 1; }
UTF=
for l in C.UTF-8 en_US.UTF-8 C.utf8; do        # awk counts characters only in a UTF-8 locale
    [ "$(LC_ALL=$l $O/bin/awk 'BEGIN { print length("ж") }' 2>/dev/null)" = 1 ] && { UTF=$l; break; }
done
[ -n "$UTF" ] || { echo "FAIL $N: no UTF-8 locale on the host for its awk"; exit 1; }

# the files: two versions of a text with changes all through it
python3 -I - $O/root <<'EOF'
import random, sys
r = random.Random(11)
words = "alpha beta gamma delta епсилон дзета ета тета iota kappa".split()
old = ["%d %s" % (i, " ".join(r.choice(words) for _ in range(r.randint(1, 6)))) for i in range(300)]
new = []
for i, l in enumerate(old):
    k = r.random()
    if k < 0.04: continue                                   # deleted
    if k < 0.08: l = l.upper()                              # changed
    new.append(l)
    if k > 0.96: new.append("inserted after %d: нова строка" % i)
open(sys.argv[1] + "/old.txt", "w").write("\n".join(old) + "\n")
open(sys.argv[1] + "/new.txt", "w").write("\n".join(new) + "\n")
def put(name, text): open(sys.argv[1] + "/" + name, "wb").write(text.encode())
# lone dots, which an ed script has to escape
put("dot1.txt", "a\n.\nb\nc\n")
put("dot2.txt", ".\na\n.\n..\nc\n.\n")
# no newline at the end of one file, then of both
put("nonl1.txt", "one\ntwo\nthree")
put("nonl2.txt", "one\n2\nthree\n")
# case and blanks: -i folds Cyrillic, Greek and Latin-1, -b and -w blanks
put("ru1.txt", "Привет, Мир\nΕλληνικά ΚΕΙΜΕΝΟ\nStraße ÄRGER\nодна   строка\nпробел в конце   \nта же строка\nбез пробелов\n")
put("ru2.txt", "привет, мир\nελληνικά κειμενο\nstraße ärger\nодна строка\nпробел в конце\nта же строка\nбез  про белов\n")
open(sys.argv[1] + "/bin1", "wb").write(b"text\x00more\n")
open(sys.argv[1] + "/bin2", "wb").write(b"text\x00less\n")
# a larger pair: 8000 lines, a tenth of them changed, many alike
big = ["%s %d" % (r.choice(words), r.randint(0, 40)) if r.random() < 0.7 else r.choice(["", "}", "{"]) for i in range(8000)]
big2 = []
for l in big:
    k = r.random()
    if k < 0.03: continue
    if k < 0.07: l = l + " ж"
    big2.append(l)
    if k > 0.97: big2.append(r.choice(words))
open(sys.argv[1] + "/big1.txt", "w").write("\n".join(big) + "\n")
open(sys.argv[1] + "/big2.txt", "w").write("\n".join(big2) + "\n")
EOF
cp tests/utils/data.txt $O/root/
(cd $O/root && diff -u old.txt new.txt > host.patch)

MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; tail $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
for f in old.txt new.txt data.txt host.patch dot1.txt dot2.txt nonl1.txt nonl2.txt ru1.txt ru2.txt bin1 bin2 big1.txt big2.txt; do
    out/tfs put $D $O/root/$f /root/$f
done
for f in awk.sh pr.sh diff.sh guest.sh calls.sh timeout.sh; do out/tfs put $D tests/utils/$f /root/$f; done

timeout 1500 python3 -I tests/lib/drive.py -t 1400 -- out/trivm $emu -d $D $boot > $O/console.raw 2>&1 <<'EOS'
sh /root/guest.sh > /root/guest.log 2>&1; echo "guest status $?"
?^guest status
init 1
?single-user mode
who > /root/who-single.txt; echo "who $?" > /root/who-single.rc; who -d > /root/who-dead.txt; echo WHO""-SINGLE
?^WHO-SINGLE
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' $O/console.raw > $O/console.log
[ $rc -eq 0 ] || bad "guest exited $rc (console $O/console.log)"
get() { out/tfs cat $D /root/$1 > $O/$1 2>/dev/null || : > $O/$1; }
for f in timeout.out guest.log awk.out pr.out diff.out g.patch g.big stty0.txt stty1.txt stty2.txt stty3.txt stty4.txt stty5.txt who-single.txt who-single.rc who-dead.txt calls.out; do get $f; done
G=$O/guest.log
has() {   # has LABEL REGEX [FILE]: a line of FILE (guest.log) matches
    if grep -Eq -- "$2" "${3:-$G}"; then ok "$1"; else bad "$1 (no /$2/ in ${3:-$G})"; fi
}

# awk and pr: the host's build of the same sources
PATH=$PWD/$O/bin:$PATH LC_ALL=$UTF sh tests/utils/awk.sh $O/root > $O/awk.host 2>&1
if cmp -s $O/awk.host $O/awk.out; then ok "awk: $(grep -c '^== ' $O/awk.host) programs as the host's build of ports/awk"
else bad "awk differs from the host's build:"; diff $O/awk.host $O/awk.out | head -20; fi
PR=$PWD/$O/bin/pr LC_ALL=C sh tests/utils/pr.sh $O/root > $O/pr.host 2>&1
if cmp -s $O/pr.host $O/pr.out; then ok "pr: $(grep -c '^== ' $O/pr.host) cases as the host's build of os/bin/pr.c"
else bad "pr differs from the host's build:"; diff $O/pr.host $O/pr.out | head -20; fi
has "pr -t -3 fills columns down" '^0 [^ ].* +66 .* +132 ' $O/pr.out
has "pr's header" '^DATE data\.txt Page 1$' $O/pr.out
[ "$(sed -n '/^== ffnotitle$/,/^status/p' $O/pr.out | tr -cd '\014' | wc -c | tr -d ' ')" = 3 ] &&
    ok "pr -t -F: a form feed after each of 3 pages" || bad "pr -t -F: want 3 form feeds ($O/pr.out)"
for c in hugegap hugenum hugecols; do
    sed -n "/^== $c\$/,/^status/p" $O/pr.out | grep -qx 'status 2' && ok "pr refuses $c" || bad "pr $c: want status 2 ($O/pr.out)"
done
DIFF=$PWD/$O/bin/diff LC_ALL=C sh tests/utils/diff.sh $O/root > $O/diff.host 2>&1
if cmp -s $O/diff.host $O/diff.out; then ok "diff: $(grep -c '^== ' $O/diff.host) cases as the host's build of pkg/src/diff"
else bad "diff differs from the host's build:"; diff $O/diff.host $O/diff.out | head -20; fi
for c in "same 0" "brief 1" "missing 2" "usage 2" "context-arg 2" "binsame 0" "case 1" "icase 1" "blanks 1" "allblanks 1" "ib 1" "iw 0" "iq 1" "rdirs 1" \
         "dirfileN 1" "hugectx 1" "hugectxc 1"; do
    has "diff ${c% *}: status ${c#* }" "^${c% *} status ${c#* }\$" $O/diff.out
done
sed -n '/^== icase$/,/^icase status/p' $O/diff.out > $O/icase.out
has "diff -i: Cyrillic, Greek and Latin-1 case is no difference" '^4,5c4,5$' $O/icase.out
[ $(grep -c '^[<>]' $O/icase.out) -eq 6 ] && ok "diff -i: only the lines with other blanks differ" || bad "diff -i shows more than lines 4, 5 and 7 ($O/icase.out)"
sed -n '/^== ib$/,/^ib status/p' $O/diff.out > $O/ib.out
[ "$(grep -c '^[<>]' $O/ib.out) $(grep -c '^7c7$' $O/ib.out)" = "2 1" ] && ok "diff -ib: case and runs of blanks are no difference" || bad "diff -ib ($O/ib.out)"
has "diff: binary files" '^Binary files bin1 and bin2 differ$' $O/diff.out
has "diff -q of binary files" '^Files bin1 and bin2 differ$' $O/diff.out
has "diff: no newline at the end" '^\\ No newline at end of file$' $O/diff.out
has "diff -e escapes a lone dot" '^[0-9]+s/\.//$' $O/diff.out
has "diff -f: forward, the letter first" '^[acd][0-9]+( [0-9]+)?$' $O/diff.out
has "diff -r: Only in" '^Only in da: onlya$' $O/diff.out
has "diff -r: a directory and a file" '^File da/kind is a directory while file db/kind is a regular file$' $O/diff.out
has "diff -r names a pair" '^diff -r da/sub/f db/sub/f$' $O/diff.out
has "diff -rN: a new file" '^> extra$' $O/diff.out
has "diff -rN: in a new directory" '^diff -rN da/newdir/n db/newdir/n$' $O/diff.out
has "diff without -r" '^Common subdirectories: da/both and db/both$' $O/diff.out
has "diff -rq" '^Files da/sub/f and db/sub/f differ$' $O/diff.out
has "diff -U with a context near LONG_MAX: one hunk of all lines" '^@@ -1,7 \+1,7 @@$' $O/diff.out

# diff and patch
has "diff: no difference, status 0" '^diff same 0$'
has "diff: normal, -u, -c, -q say 1" '^diff -q 1$'
has "diff: a missing file, status 2" '^diff missing 2$'
has "patch takes diff -u to the new file" '^round trip -u$'
has "patch -R back to the old" '^reverse -R$'
has "patch of diff -c" '^round trip -c$'
has "patch of a normal diff" '^round trip normal$'
has "trinix's patch, the host's diff -u" '^host diff -u applied$'
has "patch of a file named by an absolute path" '^patch of an absolute path$'
has "ed takes diff -e to the new file" '^round trip -e$'
has "ed of diff -e with lone dots" '^round trip -e dots$'
has "patch of diff -u, the larger pair" '^round trip big$'
has "diff -ruN, patch -p1" '^patch -p1 of diff -ruN$'
has "patch refuses what is no diff" '^patch garbage [1-9]'
has "patch refuses a header name with .. after -p" '^patch refuses \.\./$'
has "patch refuses an absolute header name" '^patch refuses /$'
cp $O/root/old.txt $O/hostpatched
if [ -s $O/g.patch ] && patch -s $O/hostpatched $O/g.patch > $O/hostpatch.log 2>&1 && cmp -s $O/hostpatched $O/root/new.txt; then
    ok "the host's patch, trinix's diff -u"
else bad "the host's patch of trinix's diff -u (log $O/hostpatch.log)"; fi
cp $O/root/big1.txt $O/hostbig
if [ -s $O/g.big ] && patch -s $O/hostbig $O/g.big > $O/hostpatch.log 2>&1 && cmp -s $O/hostbig $O/root/big2.txt; then
    ok "the host's patch, trinix's diff -u of the larger pair"
else bad "the host's patch of trinix's diff -u of the larger pair (log $O/hostpatch.log)"; fi

# stty
has "od -tx1: a byte a column, two digits" '^od x1 \[ +41 +0a +01\]$'
has "od -tx4: leading zeros" '^od x4 \[ +00000001\]$'
has "od -to1: three octal digits" '^od o1 \[ +010\]$'
has "stty -a shows what was set" '^isig -icanon iexten -echo echoe ' $O/stty1.txt
has "stty: min, time" 'min = 2; time = 1;' $O/stty1.txt
has "stty: a character" 'intr = \^X;' $O/stty1.txt
has "stty: erase ^H" 'erase = \^H;' $O/stty1.txt
has "stty: -opost" '(^| )-opost( |$)' $O/stty1.txt
has "stty -g restores" '^stty -g restores$'
has "stty -a after: echo, icanon" '^isig icanon iexten echo ' $O/stty2.txt
has "stty raw" '^-isig -icanon -iexten ' $O/stty3.txt
has "stty sane" '^isig icanon iexten echo echoe echok ' $O/stty4.txt
has "stty refuses an unknown mode" '^stty unknown 1$'
has "stty refuses -cs8 (a field)" '^stty -cs8 1$'
has "stty refuses -tab3 (a field)" '^stty -tab3 1$'
has "stty refuses a negative field of -g's form" '^stty negative 1$'
has "stty -a after it" '^stty -a after 0$'
grep -Eq -- '(^| )-(cs8|tab3)( |$)' $O/stty5.txt && bad "stty -a shows -cs8 or -tab3 ($O/stty5.txt)" || ok "stty -a shows cs8 and tab3 as fields"
has "stty size" '^[0-9]+ [0-9]+$'

# getconf
[ $M = trivm ] && has "getconf ARG_MAX" '^getconf ARG_MAX 177147$'
[ $M = riscv64 ] && has "getconf ARG_MAX" '^getconf ARG_MAX 262144$'
has "getconf CLK_TCK" '^getconf CLK_TCK 100$'
has "getconf CHAR_BIT on $M" "^getconf CHAR_BIT $bits\$"
has "getconf PATH" '^getconf PATH /bin:/sbin:/usr/bin$'
[ $M = trivm ] && has "getconf PAGESIZE" '^getconf PAGESIZE 2187$'
has "getconf _NPROCESSORS_ONLN" '^getconf _NPROCESSORS_ONLN [1-9]'
has "getconf NAME_MAX /" '^getconf NAME_MAX 255$'
has "getconf refuses an unknown name" '^getconf unknown [1-9]'

# who
has "who: the console's login" '^root +console +[A-Z][a-z][a-z] +[0-9]+ [0-9][0-9]:[0-9][0-9]$'
has "who -q" '^# users=1$'
has "who -b" '^ +system boot +[A-Z][a-z][a-z] '
has "who -H" '^NAME +LINE +TIME'
has "who -Tu: state, idle, pid" '^root +[-+?] console .* +[0-9]+$'
[ "$(cat $O/who-single.rc)" = "who 0" ] && [ $(grep -c . $O/who-single.txt) -eq 0 ] && ok "who: nobody after init 1 ended the session" ||
    bad "who after init 1 still shows: $(cat $O/who-single.txt)"
has "who -d: the session's record, dead" '^root +console ' $O/who-dead.txt

# calls.sh: the calls the manual pages found wrong, through the utilities
C=$O/calls.out
has "grep -w" '^grep -w cat: cat\|the cat sat\|$' $C
has "grep -w, a Cyrillic word" '^grep -w кот: кот\|рыжий кот\|$' $C
has "grep \\<...\\>" '^grep bre: cat\|the cat sat\|$' $C
has "grep -E \\<(...)" '^grep ere: cat\|catalog\|the cat sat\|cat_x\|кот\|котик\|рыжий кот\|$' $C
has "grep ...\\>" '^grep end: cat\|the cat sat\|bobcat\|$' $C
has "sed s/\\<cat\\>/" '^sed bre: a dog, a bobcat$' $C
has "mkfifo" '^mkfifo 0$' $C
has "ls -l shows a FIFO" '^p$' $C
has "a FIFO, writer first" '^through the fifo$' $C
has "a FIFO, reader first" '^reader first$' $C
has "a FIFO: cat p & echo hi > p" '^hi$' $C
has "mknod p" '^fp is a fifo$' $C
has "mknod c" '^nul is a device$' $C
has "mknod c by a user fails" '^mknod c by a user [1-9]' $C
has "chown -R of one's own files to oneself" '^chown -R to self 0$' $C
has "chown of one's file to one's group" '^chown to own group 0$' $C
has "chown of one's file to another user fails" '^chown away [1-9]' $C
has "devfs: /dev lists the fixed devices" '^dev: bpf console disk log mouse null pts pty0 .*pty7 random tty (ttyv[0-9] )*urandom zero $' $C
has "devfs: /dev/log is a link to syslogd's socket" '^log: /var/run/log$' $C
has "devfs: /dev/pts" '^pts: 0 1 2 3 4 5 6 7 $' $C
has "devfs: /dev/null is crw-rw-rw-" '^crw-rw-rw-$' $C
has "devfs: /dev/disk is crw-------" '^crw-------$' $C
has "devfs: nothing made in /dev" '^make in /dev [1-9]' $C
has "devfs: chmod and chown of a terminal" '^pts5: crw--w---- 1000$' $C
has "devfs: no chmod of a directory" '^chmod /dev/pts [1-9]' $C
has "devfs: no rm" '^rm /dev/zero [1-9]' $C
has "devfs: no mknod" '^mknod in /dev [1-9]' $C
has "devfs: /dev/null" '^/dev/null takes it$' $C
has "devfs: .. of /dev/pts and /dev" '^dev \.\.: /dev ([0-9]+) \1$' $C
has "kernel.rtc_offset moves the wall time back and forth" '^rtc_offset moves 60 60 0$' $C
has "flock -n while it is held" '^flock -n while held 1$' $C
has "flock -n when free" '^flock -n free 0$' $C
has "flock -s twice" '^flock -s twice 0$' $C
[ "$(grep -c '^inside$' $C)" = 3 ] && ok "chroot: /, .. at the root" || bad "chroot (want 3 lines 'inside' in $C)"
has "chroot by a user fails" '^chroot by a user [1-9]' $C
has "nice" '^nice 0$' $C
has "nice -5 by a user refused" '^nice -5 by a user refused$' $C
has "renice" '^renice 0$' $C
has "cron: this month's job" "^cron: this month's job ran [2-9] times$" $C
has "cron: not last month's job" "^cron: last month's job did not run$" $C
has "1500 files made" '^many files: *1500$' $C
has "rm * over 1500 names (ARG_MAX)" '^rm \* 0: *0 left$' $C
has "120 processes at once (NPROC)" '^sleepers: 120$' $C
has "and gone after kill" '^after kill: 0$' $C
out/tfs fsck $D 2>&1 | grep -q 'in use; clean$' && ok "the host's fsck with a FIFO on the disk" ||
    { bad "the host's fsck with a FIFO (/root/kept.fifo)"; out/tfs fsck $D 2>&1 | tail -3; }

for c in 'child 7' 'disabled 8' 'minutes 0' 'hours 0' 'expired 124' 'kill 137' 'numeric 137' 'escalation 137' 'sigprefix 124' 'signalled 143' 'missing 127' 'cannot-exec 126' 'invalid 125' 'bad-signal 125' 'bad-killafter 125' 'overflow 125' 'usage 125' 'delimiter 0'; do
    has "timeout $c" "^timeout $c\$" $O/timeout.out
done

[ $fail -eq 0 ] || { echo "--- $G"; cat $G | head -60; }
[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
