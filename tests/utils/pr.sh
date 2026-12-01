# tests/utils/pr.sh DIR - pr over data.txt and old.txt in DIR, for the
# utils suite: in trinix with /bin/pr, on the host with os/bin/pr.c built
# by the host's cc ($PR); every line must be the same. A header's date
# (the file's time, which differs) is printed as DATE.
P=${PR:-pr}
cd ${1:-.} || exit 1
t() { n=$1; shift; echo "== $n"; "$@" 2>&1; echo "status $?"; }
{
t plain $P -t data.txt
t columns $P -t -3 old.txt
t across $P -t -3 -a old.txt
t separator $P -t -2 -s, old.txt
t width $P -t -4 -w 40 old.txt
t number $P -t -n data.txt
t number2 $P -t -n:3 -2 data.txt
t double $P -t -d -o 4 data.txt
t tabs $P -t -e4 -i3 data.txt
t merge $P -t -m data.txt old.txt
t pages $P -l 15 -h HEAD data.txt
t start $P -l 14 +3 old.txt
t formfeed $P -F -l 20 data.txt
t stdin $P -l 12 -d < data.txt
t short $P -l 8 data.txt
t missing $P -t no-such-file
t quiet $P -r -t no-such-file
t numwide $P -t -n:300 -2 data.txt
t ffnotitle $P -t -F -l 3 data.txt
t hugegap $P -t -e1000000000 data.txt
t hugenum $P -t -n1000000 data.txt
t hugecols $P -t -99999999999 data.txt
} | sed 's/^\( *\)[A-Z][a-z][a-z] [ 0-9][0-9] [0-9][0-9]:[0-9][0-9] [0-9][0-9][0-9][0-9] /\1DATE /'
