# tests/utils/calls.sh - the utilities over calls the manual pages
# found wrong or missing, in trinix (run by guest.sh): grep -w (\< and
# \> in libc's regular expressions), mkfifo and mknod, flock, chroot,
# nice and renice, and cron's month field. One line per result.
cd /root

# grep -w and the word boundaries, Cyrillic words too
printf 'cat\ncatalog\nthe cat sat\nbobcat\ncat_x\nкот\nкотик\nрыжий кот\n' > words.txt
echo "grep -w cat: $(grep -w cat words.txt | tr '\n' '|')"
echo "grep -w кот: $(grep -w кот words.txt | tr '\n' '|')"
echo "grep bre: $(grep '\<cat\>' words.txt | tr '\n' '|')"
echo "grep ere: $(grep -E '\<(cat|кот)' words.txt | tr '\n' '|')"
echo "grep end: $(grep 'cat\>' words.txt | tr '\n' '|')"
echo "sed bre: $(echo 'a cat, a bobcat' | sed 's/\<cat\>/dog/g')"

# mkfifo: a named pipe between two processes, in both orders
rm -f ff; mkfifo ff; echo "mkfifo $?"
ls -l ff | cut -c1
(echo through the fifo > ff) & cat ff; wait
cat ff > ff.out & echo reader first > ff; wait; cat ff.out
rm -f p; mkfifo p; cat p & echo hi > p; wait; rm -f p
mknod fp p; echo "mknod p $?"; test -p fp && echo "fp is a fifo"
mknod nul c 2 0; echo "mknod c $?"; echo gone > nul; test -c nul && echo "nul is a device"
su user -c 'mknod /tmp/unul c 2 0' 2> /dev/null; echo "mknod c by a user $?"
rm -f ff fp nul ff.out
mkfifo kept.fifo; echo "a FIFO stays for the host's fsck" 

# flock: held by the command's open file; -n gives up at once
flock lk sh -c 'flock -n lk true; echo "flock -n while held $?"'
flock -n lk true; echo "flock -n free $?"
flock -s lk flock -s -n lk true; echo "flock -s twice $?"

# chroot: a tree with a shell and cat (static programs)
mkdir -p jail/bin jail/etc; cp /bin/sh /bin/cat jail/bin; echo inside > jail/etc/marker
chroot jail /bin/cat /etc/marker
chroot jail /bin/sh -c 'cd /..; cat etc/marker; cat /bin/../../etc/marker'
su user -c 'chroot /root/jail /bin/true' 2> /dev/null; echo "chroot by a user $?"

# nice and renice: the C test (calltest nice) checks the values; here
# the commands run, and lowering is root's
nice -n 5 true; echo "nice $?"
su user -c 'nice -n -5 true' 2>&1 | grep -q 'setpriority' && echo "nice -5 by a user refused"
sleep 30 & renice -n 3 -p $!; echo "renice $?"; kill $!

# cron: a job for this month runs; one for the month before must not
# (the month field was compared with a month counted from 0). The test
# waits for this month's job to run twice: by then cron's first pass,
# which would have started the other job too, is long over.
m=$(date +%m); m=${m#0}; p=$((m - 1)); [ $p -eq 0 ] && p=12
rm -f cron-now cron-before
printf '* * * %d * echo before >> /root/cron-before\n* * * %d * echo now >> /root/cron-now\n' $p $m > crontab.t
cron -n -f /root/crontab.t > cron.log 2>&1 &
c=$!
i=0; while [ "$(cat cron-now 2> /dev/null | grep -c now)" -lt 2 ] && [ $i -lt 200 ]; do sleep 1; i=$((i + 1)); done
kill $c; wait $c 2> /dev/null
echo "cron: this month's job ran $(cat cron-now 2> /dev/null | grep -c now) times"
test -e cron-before || echo "cron: last month's job did not run"
