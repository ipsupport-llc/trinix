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
# chown by a file's owner: to itself (and its group) yes, away no
su user -c 'mkdir -p /tmp/uo/d; echo x > /tmp/uo/d/f; chown -R user /tmp/uo; echo "chown -R to self $?"; chown user:user /tmp/uo/d/f; echo "chown to own group $?"; chown root /tmp/uo/d/f 2> /dev/null; echo "chown away $?"'
rm -rf /tmp/uo
rm -f ff fp nul ff.out
mkfifo kept.fifo; echo "a FIFO stays for the host's fsck" 

# devfs: /dev is the kernel's; nothing is made, changed or removed there
echo "dev: $(ls /dev | tr '\n' ' ')"
echo "pts: $(ls /dev/pts | tr '\n' ' ')"
ls -l /dev/null /dev/disk | cut -c1-10
echo "log: $(ls -l /dev/log | sed "s/.* -> //")"
touch /dev/x 2> /dev/null; echo "make in /dev $?"
chmod 620 /dev/pts/5; chown 1000 /dev/pts/5; echo "pts5: $(ls -l /dev/pts/5 | cut -c1-10) $(ls -ln /dev/pts/5 | awk '{print $3}')"
chmod 666 /dev/pts/5; chown 0 /dev/pts/5
chmod 600 /dev/pts 2> /dev/null; echo "chmod /dev/pts $?"
rm /dev/zero 2> /dev/null; echo "rm /dev/zero $?"
mknod /dev/n2 c 2 0 2> /dev/null; echo "mknod in /dev $?"
echo through > /dev/null && echo "/dev/null takes it"
echo "dev ..: $(cd /dev/pts/.. && pwd) $(ls -di /dev/.. | awk '{print $1}') $(ls -di / | awk '{print $1}')"

# kernel.rtc_offset: the machine's clock in local time; the wall time moves by it
a=$(date +%s); sysctl kernel.rtc_offset=3600 > /dev/null; b=$(date +%s); sysctl kernel.rtc_offset=0 > /dev/null; c=$(date +%s)
echo "rtc_offset moves $(( (a - b + 30) / 60 )) $(( (c - b + 30) / 60 )) $(sysctl -n kernel.rtc_offset 2>/dev/null || cat /proc/sys/kernel/rtc_offset)"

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

# exec's argument limit (ARG_MAX): rm * over 1500 names of 20 characters,
# some 31 KB and 1500 arguments (the old limit was 19683 and 256)
mkdir -p /tmp/many && cd /tmp/many
i=0; while [ $i -lt 1500 ]; do : > "file-with-name-$i"; i=$((i + 1)); done
echo "many files: $(ls | wc -l)"
rm *; echo "rm * $?: $(ls | wc -l) left"
cd /tmp

# NPROC: 120 processes at once (the table had 64 slots)
i=0; while [ $i -lt 120 ]; do sleep 60 & i=$((i + 1)); done
echo "sleepers: $(ps | grep -c '[s]leep 60')"
kill $(jobs -p) 2> /dev/null; wait 2> /dev/null
echo "after kill: $(ps | grep -c '[s]leep 60')"
