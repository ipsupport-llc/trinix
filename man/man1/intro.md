# INTRO(1)

## NAME

intro - the commands, by topic

## SYNOPSIS

    man NAME
    man -k WORD

## DESCRIPTION

Section 1 of the manual has the commands anyone may run; section 8
those of the administrator. Most of the usual Unix ones come from
sbase; trinix's own programs cover what is particular to the system.
`ls /bin /sbin /pkg/bin` lists what is installed.

### Files and directories

ls(1), cp(1), mv(1), rm(1), ln(1), link(1), unlink(1), mkdir(1),
rmdir(1), touch(1), chmod(1), chown(1), chgrp(1), find(1), du(1),
df(1), pwd(1), basename(1), dirname(1), readlink(1), mktemp(1),
mkfifo(1), sync(1), xinstall(1), flock(1), deco(1)

### Text

cat(1), more(1), mdv(1), head(1), tail(1), grep(1), sed(1), sort(1),
uniq(1), cut(1), paste(1), join(1), comm(1), tr(1), wc(1), nl(1),
fold(1), expand(1), unexpand(1), cols(1), rev(1), tee(1), split(1),
strings(1), od(1), tsort(1), sponge(1), cmp(1), diff(1), patch(1),
awk(1), pr(1), ed(1), vi(1), kilo(1)

### Archives, compression, checksums

tar(1), gzip(1), bzip2(1), cksum(1), md5sum(1), sha256sum(1),
uuencode(1), tbytes(1)

### Processes and the system

ps(1), top(1), kill(1), nice(1), nohup(1), setsid(1), time(1),
sleep(1), uptime(1), nproc(1), uname(1), hostname(1), date(1), cal(1),
tty(1), stty(1), clear(1), logger(1), getconf(1), screen(1)

### Users

id(1), whoami(1), who(1), logname(1), su(1), passwd(1)

### The shell and scripts

sh(1), test(1), expr(1), printf(1), echo(1), env(1), printenv(1),
xargs(1), true(1), seq(1), yes(1), which(1), pathchk(1), dc(1)

### The network

ping(1), nc(1), netstat(1), wget(1), tlsget(1), ssh(1), scp(1),
dropbearkey(1)

### Programming

cc(1), trc(1), tas(1), tld(1), make(1), ty(1), tdb(1), lua(1),
sqlite3(1), agent(1)

### Neural networks

tnn(1), trilm(1)

### The manual

man(1), and man(7) for how a page is written. The administrator's
commands are in section 8: rc(8), service(8), sysrc(8), pkg(8),
shutdown(8), ifconfig(8), mount(8), fsck(8), adduser(8) and the rest
(`man -k` finds them).

## STANDARDS

Each page's STANDARDS says what of POSIX that command does and leaves
out.

## SEE ALSO

man(1), intro(7), hier(7), sh(1)
