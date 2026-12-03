# TRUE(1)

## NAME

true, false - do nothing, successfully or not

## SYNOPSIS

    true
    false

## DESCRIPTION

**true** does nothing and exits with 0; **false** does nothing and
exits with 1. Both ignore their arguments. They serve as conditions
in the shell: an endless loop, or a command that must fail.

sh(1) has both as builtins; /bin/true and /bin/false are the programs
for other callers.

## EXIT STATUS

true: 0. false: 1.

## EXAMPLES

    while true; do date; sleep 60; done
    false || echo "false failed, as it should"

## STANDARDS

POSIX true and false.

## SEE ALSO

sh(1), test(1)
