# tests/utils/guest.sh - the utils suite's commands in trinix, in /root
# with the files tests/utils/run.sh put there; it prints a line per
# result and leaves files that run.sh reads after the guest stops.
cd /root
sh awk.sh /root > awk.out 2>&1
echo "awk.sh done"
sh pr.sh /root > pr.out 2>&1
echo "pr.sh done"
sh diff.sh /root > diff.out 2>&1
echo "diff.sh done"

# diff and patch: every format back to the new file, the host's patch
diff old.txt old.txt; echo "diff same $?"
diff old.txt new.txt > g.normal; echo "diff normal $?"
diff -u old.txt new.txt > g.patch; echo "diff -u $?"
diff -c old.txt new.txt > g.context; echo "diff -c $?"
diff -q old.txt new.txt; echo "diff -q $?"
diff no-such-file old.txt > /dev/null 2>&1; echo "diff missing $?"
cp old.txt w1; patch -s w1 g.patch; echo "patch -u $?"; cmp w1 new.txt && echo "round trip -u"
patch -s -R w1 g.patch && cmp w1 old.txt && echo "reverse -R"
cp old.txt w2; patch -s w2 g.context && cmp w2 new.txt && echo "round trip -c"
cp old.txt w3; patch -s w3 g.normal && cmp w3 new.txt && echo "round trip normal"
cp old.txt w4; patch -s w4 host.patch && cmp w4 new.txt && echo "host diff -u applied"
cp old.txt /tmp/w9; patch -s /tmp/w9 g.patch && cmp /tmp/w9 new.txt && echo "patch of an absolute path"
mkdir -p ta/sub tb/sub; cp old.txt ta/sub/f; cp new.txt tb/sub/f; echo only here > tb/extra
diff -ruN ta tb > g.rpatch; echo "diff -ruN $?"
(cd ta && patch -s -p1 < ../g.rpatch) && cmp ta/sub/f tb/sub/f && cmp ta/extra tb/extra && echo "patch -p1 of diff -ruN"
diff -e old.txt new.txt > g.ed
cp old.txt w6; (cat g.ed; echo w; echo q) | ed -s w6 && cmp w6 new.txt && echo "round trip -e"
cp dot1.txt w7; (diff -e dot1.txt dot2.txt; echo w; echo q) | ed -s w7 && cmp w7 dot2.txt && echo "round trip -e dots"
diff -u big1.txt big2.txt > g.big
cp big1.txt w8; patch -s w8 g.big && cmp w8 big2.txt && echo "round trip big"
cp old.txt w5; printf 'not a diff\n' | patch -s w5 > /dev/null 2>&1; echo "patch garbage $?"
# a patch's file names may not leave the current directory (no unveil)
mkdir -p tp/in; rm -f tp/escape.txt /tmp/abs.txt
printf '%s\n' '--- a/../escape.txt' '+++ b/../escape.txt' '@@ -0,0 +1 @@' '+escaped' > evil.patch
(cd tp/in && patch -s -t -p1 < ../../evil.patch > ../../evil.log 2>&1)
[ ! -e tp/escape.txt ] && grep -q '^Refusing file name \.\./escape\.txt' evil.log && echo "patch refuses ../"
printf '%s\n' '--- /tmp/abs.txt' '+++ /tmp/abs.txt' '@@ -0,0 +1 @@' '+escaped' > abs.patch
(cd tp/in && patch -s -t -p0 < ../../abs.patch > ../../abs.log 2>&1)
[ ! -e /tmp/abs.txt ] && grep -q '^Refusing file name /tmp/abs\.txt' abs.log && echo "patch refuses /"

# stty: set modes and characters, read them back, restore with -g
old=$(stty -g)
stty -echo -icanon min 2 time 1 intr ^X erase ^H -opost; stty -a > stty1.txt; stty $old
[ "$(stty -g)" = "$old" ] && echo "stty -g restores"
stty -a > stty2.txt
stty > stty0.txt; echo "stty status $?"
stty raw; stty -a > stty3.txt; stty sane; stty -a > stty4.txt; stty $old
stty no-such-mode 2> /dev/null; echo "stty unknown $?"
stty -cs8 2> /dev/null; echo "stty -cs8 $?"
stty -tab3 2> /dev/null; echo "stty -tab3 $?"
stty "$(stty -g | sed 's/^\([^:]*:[^:]*:\)[^:]*/\1-1/')" 2> /dev/null; echo "stty negative $?"
stty -a > stty5.txt; echo "stty -a after $?"; stty $old
stty size

# od: a size after the type, values in full width
echo "od x1 [$(printf 'A\n\001' | od -An -tx1 | head -1)]"
echo "od x4 [$(printf '\001\000\000\000' | od -An -tx4 | head -1)]"
echo "od o1 [$(printf '\010' | od -An -to1 | head -1)]"

# getconf
for v in ARG_MAX CLK_TCK OPEN_MAX PAGESIZE LINE_MAX CHAR_BIT PATH _NPROCESSORS_ONLN HOST_NAME_MAX; do
    echo "getconf $v $(getconf $v)"
done
echo "getconf NAME_MAX $(getconf NAME_MAX /)"
echo "getconf PATH_MAX $(getconf PATH_MAX /)"
getconf NO_SUCH_NAME > /dev/null 2>&1; echo "getconf unknown $?"

# who: the console's login (autologin)
who; echo "who status $?"
who -q
who am i
who -b
who -H
who -Tu

# the utilities over calls the manual pages found wrong (calls.sh)
sh calls.sh > calls.out 2>&1
echo "calls.sh done"
sh timeout.sh > timeout.out 2>&1
echo "timeout.sh done"
