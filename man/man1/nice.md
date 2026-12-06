# NICE(1)

## NAME

nice - run a command at another scheduling priority

## SYNOPSIS

    nice [-n INCREMENT] COMMAND [ARG...]

## DESCRIPTION

**nice** adds INCREMENT (10 when it is not given) to its own nice
value, keeping the result within the system's limits, and then runs
COMMAND with its ARGs in its place. A larger nice value asks for a
smaller share of the processor; a negative INCREMENT, which raises the
priority, is for the superuser.

When the nice value cannot be set (a user asking for a lower one),
nice says so and runs COMMAND anyway. trinix's scheduler gives a
process with a higher nice value fewer turns while others want the
processor: at 19 beside processes at 0, about one tick in nine
(getpriority(2)).

## OPTIONS

- **-n** *INCREMENT*: the amount to add, from -20 to 19.

## EXIT STATUS

The exit status of COMMAND; 127 when COMMAND was not found, 126 when
it was found but could not be run.

## EXAMPLES

    nice make
    nice -n 19 tar czf /tmp/home.tgz /home

## STANDARDS

POSIX nice, without the old form `nice -INCREMENT`.

## SEE ALSO

getpriority(2), renice(8), nohup(1), top(1)
