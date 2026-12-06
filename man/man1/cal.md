# CAL(1)

## NAME

cal - print a calendar

## SYNOPSIS

    cal [-1 | -3 | -y | -n N] [-s | -m | -f DAY] [-c COLUMNS] [[MONTH] YEAR]

## DESCRIPTION

**cal** prints the calendar of a month, several months or a year.
Without arguments it shows the current month. With only YEAR it shows
the whole year; with MONTH (1 to 12) and YEAR, that month. YEAR is
written in full: `cal 26` is the year 26, not 2026.

Months are laid out side by side, three to a row unless -c says
otherwise. When the output is a terminal, today's date is shown in
reverse video.

The calendar is Julian up to September 1752 and Gregorian after it;
September 1752 lacks the eleven days, 3 to 13, that the change left
out.

## OPTIONS

- **-1**: one month.
- **-3**: three months: the one before, this one and the next.
- **-y**: the twelve months of the year, from January.
- **-n** *N*: N months, starting with the given or current month.
- **-s**: weeks start on Sunday (the default).
- **-m**: weeks start on Monday.
- **-f** *DAY*: weeks start on DAY, 0 (Sunday) to 6 (Saturday).
- **-c** *COLUMNS*: put COLUMNS months in a row.

## EXIT STATUS

0, or 1 for a wrong command line or a bad month or year.

## EXAMPLES

    cal               # this month
    cal 2027          # all of 2027
    cal 9 1752        # the month the calendar changed
    cal -m -3         # three months, weeks from Monday

## STANDARDS

POSIX cal takes only `[[MONTH] YEAR]`; every option here is an
extension. On trinix the current date is taken in UTC.

## SEE ALSO

date(1)
