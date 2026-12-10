# TEE(1)

## NAME

tee - copy the standard input to files and the standard output

## SYNOPSIS

    tee [-ai] [FILE...]

## DESCRIPTION

**tee** copies its standard input to its standard output and to each
FILE, making a FILE that does not exist and emptying one that does. A
FILE that cannot be opened or written is reported, and the copying
goes on to the others.

## OPTIONS

- **-a**: add to the end of each FILE instead of emptying it.
- **-i**: ignore the interrupt signal (SIGINT), so Ctrl-C does not
  stop **tee** in the middle of a pipeline.

## EXIT STATUS

0 when everything was written, 1 when a FILE could not be opened or
written, or the input could not be read.

## EXAMPLES

    make 2>&1 | tee build.log
    echo 'nameserver 10.0.0.1' | tee -a /etc/resolv.conf
    ls | tee list | wc -l

## STANDARDS

POSIX tee, with -a and -i.

## SEE ALSO

cat(1), sponge(1), sh(1)
