# RENICE(8)

## NAME

renice - change the scheduling priority of running processes

## SYNOPSIS

    renice -n INCREMENT [-g | -p | -u] ID...

## DESCRIPTION

**renice** adds INCREMENT to the nice value of each process named by
ID, keeping the result within -20 to 19. A higher nice value means a
lower priority. Each ID is a process id (the default, or with -p), a
process group id (-g), or a user name (-u), meaning every process of
that user.

Raising a nice value needs the process to be the caller's (its user
id, real or effective, is the caller's); lowering one is root's
(getpriority(2)). The scheduler gives a process with a higher nice
value fewer turns while others want the processor.

## OPTIONS

- **-n** *INCREMENT*: the change, from -20 to 19 (required).
- **-p**: the IDs are process ids.
- **-g**: the IDs are process group ids.
- **-u**: the IDs are user names.

## EXIT STATUS

0 when every process was changed; 1 when one was not (no such
process or user, not the caller's, or lowered by a user), or for a
wrong command line.

## EXAMPLES

    renice -n 5 -p 123
    renice -n 10 -u alice

## STANDARDS

renice is in POSIX, and this one takes POSIX's form: -n with an
increment and -g, -p or -u. -u takes only names, not numeric user
ids. This is sbase's renice (suckless.org, MIT license), built
unchanged.

## SEE ALSO

getpriority(2), nice(1), ps(1), top(1), kill(1)
