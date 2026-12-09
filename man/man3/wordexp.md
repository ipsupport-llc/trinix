# WORDEXP(3)

## NAME

wordexp, wordfree - expand words as the shell does

## SYNOPSIS

    #include <wordexp.h>

    typedef struct { size_t we_wordc; char **we_wordv; size_t we_offs; } wordexp_t;
    int wordexp(const char *words, wordexp_t *we, int flags);
    void wordfree(wordexp_t *we);

    WRDE_DOOFFS 1  WRDE_APPEND 2  WRDE_NOCMD 4  WRDE_REUSE 8  WRDE_SHOWERR 16  WRDE_UNDEF 32

## DESCRIPTION

**wordexp** expands *words* as sh(1) expands the arguments of a
command: tildes, parameters, command substitutions, arithmetic, field
splitting at IFS, pathname expansion and quote removal. It stores the
resulting words, as strings it allocates, in `we->we_wordv`, ended by
a null pointer, and their count in `we->we_wordc`.

The expansion is done by /bin/sh itself: wordexp runs `sh -c` with
*words* in `eval "set -- ..."` and reads the words back through a
pipe. The shell runs with the caller's environment, working
directory and standard input, so a command substitution in *words*
runs a program as the caller. What sh cannot expand, wordexp cannot
either (sh(1), STANDARDS).

Before anything runs, wordexp scans *words* as the shell's lexer would
and refuses an unquoted newline or one of `| & ; < > ( ) { }`
(WRDE_BADCHAR), and an unbalanced quote, backquote, `$(` or `${`
(WRDE_SYNTAX).

*flags*:

- **WRDE_DOOFFS**: leave `we->we_offs` null pointers at the start of
  `we_wordv` (for execv's argument zero and the like); the count does
  not include them;
- **WRDE_APPEND**: add the words to those of an earlier call with the
  same *we*;
- **WRDE_NOCMD**: refuse a command substitution, `$(...)` or
  backquotes, with WRDE_CMDSUB, before running anything. Inside
  `${...}` a `'` quotes nothing, as in sh's lexer, so a `$(` after it
  is refused too;
- **WRDE_REUSE**: *we* holds words of an earlier call: free them first;
- **WRDE_SHOWERR**: let the shell's error messages through to standard
  error (otherwise they go to /dev/null);
- **WRDE_UNDEF**: an unset variable is an error (`set -u`), WRDE_BADVAL.

**wordfree** frees the words and the array of *we*.

## EXIT STATUS

0 on success, else one of:

- **WRDE_BADCHAR** (2): an unquoted special character.
- **WRDE_SYNTAX** (5): an unbalanced quote or substitution, or the
  shell failed on the words.
- **WRDE_CMDSUB** (4): a command substitution under WRDE_NOCMD.
- **WRDE_BADVAL** (3): under WRDE_UNDEF, the shell failed, as it does
  on an unset variable.
- **WRDE_NOSPACE** (1): no memory, or no pipe or process for the shell.

On failure *we* has no words, or, with WRDE_APPEND, the words it had
before.

## EXAMPLES

    wordexp_t we;
    if (wordexp("~/notes/*.txt \"$HOME\"", &we, WRDE_NOCMD) == 0) {
        for (size_t i = 0; i < we.we_wordc; i++) puts(we.we_wordv[i]);
        wordfree(&we);
    }

## STANDARDS

POSIX.1, with these differences. Under WRDE_UNDEF any failure of the
shell is reported as WRDE_BADVAL, and without it as WRDE_SYNTAX. A
word may not hold the character with code 1, which separates the
words on the pipe. The expansion is sh's, so `~user` is not expanded
and arithmetic has sh's operators only.

## SEE ALSO

sh(1), fork(2), execve(2)
