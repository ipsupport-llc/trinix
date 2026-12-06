# TEST(1)

## NAME

test, [ - check files, compare strings and numbers

## SYNOPSIS

    test [EXPRESSION]
    [ [EXPRESSION] ]

## DESCRIPTION

**test** evaluates EXPRESSION and exits 0 when it is true, 1 when it is
false. It writes nothing. Called as `[`, it wants `]` as its last
argument, which is not part of the expression.

sh(1) has test and `[` as builtins, which are what a command line or a
script run by the shell uses; this page describes the program
/bin/test, which other programs (find(1), xargs(1), env(1)) can run.
There is no /bin/[ program; the program acts as `[` when it is called
by the name `[` or a path that ends in `/[`.

EXPRESSION is from none to four arguments, and its meaning depends on
how many there are:

- none: false.
- one, STRING: true when STRING is not empty.
- two: `! STRING` is true when STRING is empty; otherwise the first is
  a test of a file or string from the list below.
- three: `A OP B` with a comparison from the list below; otherwise
  `!` followed by a test of two arguments, negated.
- four: `!` followed by a test of three arguments, negated.

More than four arguments is an error. There are no `-a`, `-o` or
parentheses to join tests: join them in the shell with `&&` and `||`.

## OPTIONS

Tests of a FILE (a FILE that does not exist makes each false; symbolic
links are followed, except by -h and -L):

- **-e** *FILE*: FILE exists.
- **-f** *FILE*: it is a regular file.
- **-d** *FILE*: it is a directory.
- **-h** *FILE*, **-L** *FILE*: it is a symbolic link.
- **-b** *FILE*, **-c** *FILE*: it is a block or character device.
- **-p** *FILE*: it is a FIFO.
- **-S** *FILE*: it is a socket.
- **-s** *FILE*: its size is more than zero.
- **-r** *FILE*, **-w** *FILE*, **-x** *FILE*: you may read, write or
  execute (for a directory: search) it, by your effective user and
  group IDs.
- **-u** *FILE*, **-g** *FILE*, **-k** *FILE*: its set-user-ID,
  set-group-ID or sticky bit is set.
- **-t** *FD*: the file descriptor FD is open on a terminal.

Tests of strings:

- **-n** *STRING*: STRING is not empty.
- **-z** *STRING*: STRING is empty.
- *A* **=** *B*, *A* **!=** *B*: the strings are equal, or not.

Comparisons of integers (an optional sign and decimal digits; anything
else is an error):

- *A* **-eq** *B*, **-ne**, **-lt**, **-le**, **-gt**, **-ge**: A is
  equal to, not equal to, less than, at most, greater than, at least B.

Comparisons of files:

- *F1* **-ef** *F2*: they are the same file (the same device and
  i-node).
- *F1* **-nt** *F2*, *F1* **-ot** *F2*: F1 was modified later, or
  earlier, than F2; false when either does not exist.

## EXIT STATUS

0 when EXPRESSION is true, 1 when it is false, 2 on an error (an
unknown test, a number that is not an integer, too many arguments, a
missing `]`).

## EXAMPLES

    test -d /tmp && echo yes
    [ "$#" -eq 2 ] || exit 2
    [ ! -e /etc/rc.conf ]
    find . -exec test -s {} \; -print

## STANDARDS

POSIX test, without -a, -o and `( )`, which POSIX marks obsolescent;
-h, -L, -S, -ef, -nt and -ot are there. The integers may be of any
length: they are compared as digit strings. On trinix a file has only
one time stamp, its modification time.

## SEE ALSO

sh(1), find(1), expr(1), stat(2), access(2)
