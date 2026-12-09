# SCP(1)

## NAME

scp - copy files to and from other hosts over ssh

## SYNOPSIS

    scp [-pr] [-l LIMIT] [-P PORT] [-i IDENTITY] [-c CIPHER] [-o OPTION]
        [-S PROGRAM] SOURCE... TARGET

## DESCRIPTION

**scp** copies files between hosts. A SOURCE or TARGET of the form
`[USER@]HOST:[PATH]` is on another host; any other is a local path.
PATH may be relative to USER's home directory, and an empty PATH is
the home directory itself. With more than one SOURCE, TARGET must be a
directory.

With a local target, scp runs /bin/cp for each local source. To copy a
local file whose name contains a colon, prefix it with `./` or use an
absolute path. A remote operand has its colon before the first slash,
as in `user@host:/tmp/file`.

For a remote file scp runs /bin/ssh (dbclient(1)), which logs in to
HOST and runs `scp -t` (to send there) or `scp -f` (to fetch from
there) on the other side, and speaks the old scp protocol with it
through the connection. The other side therefore needs an scp program.
A copy between two remote hosts is run by ssh on the first one.

ssh does the authentication: keys in ~/.ssh/id\_dropbear, then a
password if the server allows it, and it checks the host key against
~/.ssh/known\_hosts.

## OPTIONS

- **-p**: keep the modification and access times and the modes of the
  files.
- **-r**: copy directories, with everything in them.
- **-l** *LIMIT*: use at most LIMIT kilobits per second.
- **-P** *PORT*: the port of the ssh server (ssh's -p).
- **-i** *IDENTITY*, **-c** *CIPHER*, **-o** *OPTION*: passed on to ssh.
- **-S** *PROGRAM*: run PROGRAM instead of /bin/ssh.
- **-v**: show the ssh command that is run (ssh itself warns that it
  does not know -v).
- **-d**, **-f**, **-t**: the other side's end of the protocol; scp
  passes them to itself.
- **-1**, **-2**, **-4**, **-6**, **-C**, **-q**, **-B**: accepted; ssh
  warns about the first five and ignores them, -q does nothing and -B
  prints that it is disabled.

## EXIT STATUS

0 when every file was copied; 1 when one was not, or ssh failed.

## FILES

- `/bin/ssh`: the ssh client scp runs.
- `/bin/cp`: used for a local-to-local copy.
- `~/.ssh/id_dropbear`, `~/.ssh/known_hosts`: the user's key and the
  hosts it knows.

## EXAMPLES

    scp notes.txt alice@example.com:
    scp -P 2222 user@10.0.2.2:report.pdf .
    scp -r src alice@example.com:backup/

OpenSSH 9 and newer use the SFTP subsystem by default when copying
to or from trinix. Use `scp -O` to use the original protocol.

    scp -P 2222 notes.txt user@127.0.0.1:

## STANDARDS

Not in POSIX. This is the scp of Dropbear 2026.94, based on OpenSSH
4.3p2's and under its BSD license (the notice is at the top of
scp.c). It speaks only the old scp
protocol, never SFTP, and has no progress meter. -F (an ssh config
file) is passed to ssh, which does not take it: it prints its version
and exits, and the copy fails.

Data on a connection without a terminal is bytes: on trivm a file
with characters outside 0..255 (a program, most text that is not
ASCII) does not survive the copy; convert it with tbytes(1) first. On
riscv64 files are bytes and copy as they are.

## SEE ALSO

dbclient(1), ssh(1), dropbear(8), dropbearkey(1), sftp-server(8), tbytes(1)
