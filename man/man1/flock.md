# FLOCK(1)

## NAME

flock - run a command while holding a lock on a file

## SYNOPSIS

    flock [-nosux] FILE COMMAND [ARG...]

## DESCRIPTION

**flock** opens FILE, creating it if need be, takes a lock on it,
runs COMMAND with ARGs (found through PATH) and waits for it. The
lock lasts until COMMAND has ended, so scripts that use the same
FILE run their commands one at a time.

## OPTIONS

- **-x**: an exclusive lock (the default).
- **-s**: a shared lock, which other shared locks may hold too.
- **-u**: release a lock instead of taking one.
- **-n**: do not wait: when the lock is held elsewhere, exit with 1 at
  once.
- **-o**: close FILE in COMMAND, so that programs COMMAND starts do
  not keep the lock.

## EXIT STATUS

COMMAND's exit status, or 128 plus the signal that killed it; 1 when
-n finds the lock taken or on an error; 126 when COMMAND could not be
run and 127 when it was not found.

## EXAMPLES

    flock /tmp/backup.lock tar czf /backup/home.tgz /home
    flock -n /tmp/sync.lock ./sync.sh || echo "already running"

## STANDARDS

Not in POSIX.

The lock is flock(2)'s, a whole-file lock held by the open FILE: it
does not meet the record locks of fcntl(2), and a lock taken without
-o is also held by COMMAND and what it starts, until the last of them
closes the file.

## SEE ALSO

flock(2), fcntl(2), sh(1)
