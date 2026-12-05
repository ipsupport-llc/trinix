# NULL(4)

## NAME

null - the empty device

## SYNOPSIS

    /dev/null           (major 2)

## DESCRIPTION

Reading /dev/null gives the end of the file at once; whatever is
written to it is accepted and thrown away.

## EXAMPLES

    make > /dev/null 2>&1      # keep the output out of sight
    cat file < /dev/null

## STANDARDS

As POSIX's /dev/null.

## SEE ALSO

zero(4), random(4)
