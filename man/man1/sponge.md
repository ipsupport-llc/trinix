# SPONGE(1)

## NAME

sponge - soak up the standard input, then write it to a file

## SYNOPSIS

    sponge FILE

## DESCRIPTION

**sponge** reads all of its standard input into a temporary file in
/tmp, and only when the input has ended writes it to FILE, replacing
what FILE held (an existing FILE keeps its permissions; a new one gets
0666 less the umask). This lets a pipeline read a file and write the
result back to the same file, which a shell redirection would empty
before it is read.

## EXIT STATUS

0 on success, 1 when the input could not be read or FILE could not be
written.

## FILES

- `/tmp/sponge-XXXXXX`: the temporary copy, removed from the directory
  as soon as it is made.

## EXAMPLES

    sort words | uniq | sponge words
    sed 's/old/new/' config | sponge config

## STANDARDS

Not in POSIX; it is the program of the moreutils collection, without
its -a (append) option. If writing FILE fails halfway, FILE is left
with only part of the data.

## SEE ALSO

tee(1), mktemp(1), sh(1)
