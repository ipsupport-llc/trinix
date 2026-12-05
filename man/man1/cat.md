# CAT(1)

## NAME

cat - join files and print them

## SYNOPSIS

    cat [-u] [FILE...]

## DESCRIPTION

**cat** copies each FILE in turn to the standard output, unchanged.
Without FILE, or for a FILE named `-`, it copies the standard input.
A file that cannot be opened is reported and skipped.

## OPTIONS

- **-u**: accepted and ignored: cat never holds output back.

## EXIT STATUS

0, or 1 when a file could not be read. An error writing the output
stops cat at once with 1.

## EXAMPLES

    cat /etc/motd
    cat head.txt - tail.txt > all.txt   # the standard input between two files
    cat > notes.txt                     # type text, end with Ctrl-D

## STANDARDS

POSIX cat, with nothing added or left out.

## SEE ALSO

head(1), tail(1), more(1), tee(1)
