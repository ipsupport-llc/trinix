#!/bin/sh
# tests/jail/run.sh [trivm|riscv64] - suite jail (rv64jail on riscv64):
# jails as FreeBSD has them (jail(8), jail(2), docs/OS.md "Jails").
# mkjail makes a tree; jail -c with parameters makes a persistent jail
# and jexec runs os/tests/jailtest.c in it as root: the machine's
# things fail (devices, disk and console nodes the host made, remount,
# modules, the kernel log, power, limits, priority, raw sockets,
# interfaces, nested jails), the host's processes are not there, `..`,
# a chroot inside and a link stay in the jail, entering with a host
# directory open (jexec < /) is refused, a terminal the host opened
# is refused, the hostname is the jail's, uname too; jls lists it, ps in
# it shows only its processes; jail -r kills what runs in it and jls is
# empty again; a jail with ip4=disable has no AF_INET and runs a
# command= to its end; a jail of /etc/jail.conf starts with exec.start
# and goes with exec.stop, by jail -c/-r and by the service jail;
# mkjail -n makes a jail in one go (tree, jail.conf block, jail_list,
# started), refuses a name it has or only digits, and --nonet gives a
# jail without AF_INET.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=jail; emu="-c 2"; boot=out/bios.trx ;;
riscv64) N=rv64jail; emu="-m rv64 --no-host-calls -c 2"; boot=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p $O
# two jails (each a copy of the base) and the base itself must fit, with
# room as the base grows: the default disk size is too tight for that
case $M in trivm) blocks=78732 ;; riscv64) blocks=65536 ;; esac
TRINIX_NO_TRILM=1 TRINIX_DISK_BLOCKS=$blocks MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
cat > $O/jail.conf <<'EOF'
# the suite's: path and hostname from the top, one jail
path = "/jails/t";
host.hostname = "conf-$name";
c {
    exec.start = "echo started-$name > /tmp/started";
    exec.stop = "echo stopping > /tmp/stopped";
    persist;
}
EOF
out/tfs put $D $O/jail.conf /etc/jail.conf
timeout 2400 python3 -I tests/lib/drive.py -t 1800 -- out/trivm $emu -d $D $boot > $O/console.raw 2>&1 <<'EOS'
mkdir /jails; mkjail /jails/t tj; echo "mkjail status $?"; mkjail /jails/t2 > /dev/null; echo "mkjail2 status $?"
if [ $(uname -m) = trivm ]; then bs=2187; else bs=4096; fi; free=$(df / | tail -1 | awk '{print $4}'); dd if=/dev/zero of=/fill bs=$bs count=$((free - 5000)) 2> /dev/null; mkjail /jails/t3 > /dev/null 2> /tmp/mk3; echo "mkjail3 status $? $(grep -c 'nothing was copied' /tmp/mk3) $(ls /jails/t3 | wc -l)"; rm -f /fill
?^mkjail status
echo marker > /jails/t/MARK; echo secret > /root/OUTSIDE
jailtest mkdev /jails/t/dev/hostdisk 5 0; jailtest mkdev /jails/t/dev/hostconsole 1 0; echo NODES-DONE
?^NODES-DONE
jail -c name=t path=/jails/t host.hostname=tj persist; echo "create status $?"
?^create status
jls
jexec t jailtest priv; jexec t jailtest see; jexec t jailtest procfs; jailtest retained 1; jexec t jailtest escape; jexec t jailtest net inherit; jexec t jailtest name tj; echo IN-DONE
?^IN-DONE
jexec t true < /; echo "dir-in status $?"
nc -l 7777 < /dev/null > /dev/null & sleep 1; echo "host sees $(netstat | grep -c ':7777 ')"; echo "jail sees $(jexec t netstat | grep -c ':7777 ')"; kill %1
jexec t uname -n; jexec t sh -c 'echo "pid-1 lines $(ps | grep -c "^ *1 ")"; echo ps-lines $(ps | wc -l)'; echo PS-DONE
?^PS-DONE
screen -dmS h sh; while ! screen -ls | grep -q '[.]h'; do sleep 1; done; jexec t jailtest pty; screen -S h -X quit; echo PTY-DONE
?^PTY-DONE
jexec t sh -c 'sleep 300 > /dev/null 2>&1 &'; sleep 1; echo "before remove $(ps | grep -c '[s]leep 300')"; jail -r t; sleep 1; echo "after remove $(ps | grep -c '[s]leep 300') $(jls | wc -l)"
?^after remove
jail -c name=n path=/jails/t ip4=disable command=/bin/jailtest net disable; echo "nonet status $?"; echo "nonet gone $(jls | wc -l)"
?^nonet gone
jail -c c; jexec c cat /tmp/started; jexec c uname -n; jail -r c; cat /jails/t/tmp/stopped; echo CONF-DONE
?^CONF-DONE
sysrc jail_enable=YES > /dev/null; sysrc jail_list=c > /dev/null; service jail start; jls -N; service jail stop; echo "svc gone $(jls | wc -l)"
?^svc gone
rm -rf /jails/t2; mkjail -n web > /tmp/mkn; echo "mkjail-n status $?"; cat /tmp/mkn; echo "conf blocks $(grep -c '^web {' /etc/jail.conf)"; sysrc jail_list; echo "web-host $(jexec web uname -n)"; echo "web-$(jexec web jailtest net inherit)"; echo MKN-DONE
?^MKN-DONE
mkjail -n web 2> /tmp/again; echo "again status $? $(grep -c 'has a jail of that name' /tmp/again)"; mkjail -n 12 2> /dev/null; echo "digits status $?"
?^digits status
jail -r web; rm -rf /jails/web; mkjail --nonet -n off > /dev/null; echo "nonet-n status $?"; echo "off-$(jexec off jailtest net disable)"; echo NONET-DONE
?^NONET-DONE
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console.raw > $O/console.log
L=$O/console.log
fail=0
[ $rc -eq 0 ] || { echo "FAIL $N: guest exited $rc (log $L)"; fail=1; }
check() {   # check LABEL REGEX
    if grep -q -- "$2" $L; then echo "ok   $N: $1"; else echo "FAIL $N: $1 (no '$2' in $L)"; fail=1; fi
}
check "mkjail makes a tree" '^mkjail: a jail tree in /jails/t ([0-9]* files'
check "a second jail fits" '^mkjail2 status 0$'
check "mkjail refuses on a disk without room, copying nothing" '^mkjail3 status 1 1 0$'
check "jail -c with parameters" '^t: created$'
check "jls lists it" '^ *1  t  *tj  *inherit  *[0-9]*  /jails/t$'
check "its root cannot touch the machine" '^jail-priv ok$'
check "the host's processes are not there" '^jail-see ok$'
check "\`..\` and a chroot inside stay in it" '^jail-escape ok$'
check "a link out stays in it" '^jail-link ok$'
check "ip4=inherit has the network" '^jail-net inherit ok$'
check "gethostname is the jail's" '^jail-name ok$'
check "uname -n too" '^tj$'
check "/proc cannot be changed from it" '^jail-procfs ok$'
check "descriptors kept from the host do not help" '^jail-retained ok$'
check "netstat on the host sees a listener" '^host sees 1$'
check "netstat in it does not" '^jail sees 0$'
check "a host directory open on entry is refused" '^jexec: jail_attach: Operation not permitted$'
check "ps in it shows no init" '^pid-1 lines 0$'
check "a terminal of the host is refused" '^jail-pty ok$'
check "a process started in it runs" '^before remove 1$'
check "jail -r kills what runs in it" '^after remove 0 1$'
check "ip4=disable has no AF_INET" '^jail-net disable ok$'
check "a command= jail returns its status" '^nonet status 0$'
check "and goes when it ends" '^nonet gone 1$'
check "jail.conf: exec.start runs in it" '^started-c$'
check "jail.conf: \$name in host.hostname" '^conf-c$'
check "jail.conf: exec.stop runs before removal" '^stopping$'
check "the service starts the jails of jail_list" '^Starting jails.$'
check "and jls -N names them" '^c$'
check "and stops them" '^svc gone 1$'
check "mkjail -n makes and starts a jail" '^mkjail-n status 0$'
check "mkjail -n: jail -c says it is created" '^web: created$'
check "mkjail -n: one block in jail.conf" '^conf blocks 1$'
check "mkjail -n: the name goes into jail_list" '^jail_list: c web$'
check "mkjail -n: its hostname" '^web-host web$'
check "mkjail -n: it has the network" '^web-jail-net inherit ok$'
check "mkjail -n refuses a name jail.conf has" '^again status 1 1$'
check "mkjail -n refuses a name of digits" '^digits status 1$'
check "mkjail --nonet -n makes one" '^nonet-n status 0$'
check "mkjail --nonet -n: no AF_INET in it" '^off-jail-net disable ok$'
grep -q 'FAILED' $L && { grep 'FAILED' $L; fail=1; }
[ $fail -eq 0 ] || tail -40 $L
[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
