# tests/utils/diff.sh DIR - diff over the files tests/utils/run.sh made
# in DIR, for the utils suite: in trinix with the diff package, on the
# host with pkg/src/diff built by the host's cc ($DIFF); every line must
# be the same. The times in -c and -u headers are printed as DATE.
D=${DIFF:-diff}
cd ${1:-.} || exit 1
rm -rf da db
mkdir -p da/sub da/onlya da/both db/sub db/newdir db/both
printf 'one\ntwo\nthree\n' > da/sub/f; printf 'one\n2\nthree\n' > db/sub/f
printf 'same\n' > da/same; printf 'same\n' > db/same
printf 'gone\n' > da/onlya/g; printf 'new\n' > db/newdir/n; printf 'extra\n' > db/extra
printf 'x\n' > da/both/x; printf 'x\n' > db/both/x
mkdir da/kind; printf 'file\n' > db/kind
t() { n=$1; shift; echo "== $n"; "$@" 2>&1; echo "$n status $?"; }
{
t normal $D old.txt new.txt
t ed $D -e old.txt new.txt
t forward $D -f old.txt new.txt
t context $D -C 1 old.txt new.txt
t unified $D -U 5 old.txt new.txt
t unified0 $D -U0 old.txt new.txt
t context0 $D -C0 old.txt new.txt
t brief $D -q old.txt new.txt
t same $D old.txt old.txt
t dots $D -e dot1.txt dot2.txt
t dotsf $D -f dot1.txt dot2.txt
t nonl $D nonl1.txt nonl2.txt
t nonlu $D -u nonl1.txt nonl2.txt
t nonlc $D -c nonl2.txt nonl1.txt
t empty $D -u /dev/null old.txt
t case $D ru1.txt ru2.txt
t icase $D -i ru1.txt ru2.txt
t blanks $D -b ru1.txt ru2.txt
t ib $D -ib ru1.txt ru2.txt
t allblanks $D -w ru1.txt ru2.txt
t iw $D -iw ru1.txt ru2.txt
t iq $D -iq ru1.txt ru2.txt
t binary $D bin1 bin2
t binsame $D bin1 bin1
t binq $D -q bin1 bin2
t big $D big1.txt big2.txt
t bigu $D -U2 big1.txt big2.txt
t stdin $D - old.txt < new.txt
t dirfile $D da/sub/f db/sub
t dirs $D da db
t rdirs $D -r da db
t rN $D -rN da db
t ruN $D -ruN da db
t rq $D -rq da db
t missing $D no-such-file old.txt
t dirfileN $D -N da db/extra
t hugectx $D -U 3812798742493 ru1.txt ru2.txt
t hugectxc $D -C 3812798742493 ru1.txt ru2.txt
echo "== usage"; $D -Z old.txt new.txt > /dev/null 2>&1; echo "usage status $?"
t context-arg $D -C x old.txt new.txt
} | sed -E 's/^((---|\+\+\+|\*\*\*) [^	]+)	.*/\1	DATE/'
