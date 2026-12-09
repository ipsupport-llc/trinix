# SLEEP(1)

## NAME

sleep - wait for a number of seconds

## SYNOPSIS

    sleep SECONDS

## DESCRIPTION

**sleep** does nothing for SECONDS seconds and exits. SECONDS is a
whole number, from 0 up; a signal that interrupts the wait does not
end it early (but one that kills the process does).

## EXIT STATUS

0 when the time has passed, 1 when SECONDS was not a valid number.

## EXAMPLES

    sleep 5
    while ! ping -c 1 host >/dev/null; do sleep 10; done

## STANDARDS

POSIX sleep. SECONDS must be a whole number: fractions (`0.5`) and
suffixes such as `m` or `h` are not taken.

## SEE ALSO

sh(1), time(1)
