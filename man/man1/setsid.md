# SETSID(1)

## NAME

setsid - run a command in a new session

## SYNOPSIS

    setsid [-f] COMMAND [ARG...]

## DESCRIPTION

**setsid** makes a new session, with itself as the leader of it and of
a new process group, without a controlling terminal, and runs COMMAND
with its ARGs in its place. Signals the terminal sends to its process
group, such as the interrupt of Ctrl-C and the hangup when it closes,
then no longer reach COMMAND.

A process group leader cannot make a new session, so when
**setsid** is one (as when the shell started it as a command of its
own) it first forks: the child goes on to run COMMAND and **setsid**
itself exits at once with 0.

## OPTIONS

- **-f**: always fork, so that **setsid** returns at once while
  COMMAND runs on.

## EXIT STATUS

When there was no fork, the exit status of COMMAND, 127 when COMMAND
was not found, 126 when it could not be run, or 1 when the session
could not be made. When it forked, 0 (or 1 if the fork failed).

## EXAMPLES

    setsid -f ./server > server.log 2>&1
    setsid sh -c 'sleep 60; echo done' &

## STANDARDS

Not in POSIX as a command (setsid(2) is the call); it is the program
of Linux's util-linux, with -f and without its -c and -w options.

## SEE ALSO

setsid(2), nohup(1), sh(1)
