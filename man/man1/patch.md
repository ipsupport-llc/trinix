# PATCH(1)

## NAME

patch - apply a diff to files

## SYNOPSIS

    patch [-bCcEeflNnRstuv] [-B PREFIX] [-D SYMBOL] [-d DIR] [-F FUZZ] [-i PATCHFILE]
          [-o OUTFILE] [-p N] [-r REJFILE] [-V t | nil | never | none] [-z SUFFIX]
          [--posix] [ORIGFILE [PATCHFILE]]
    patch < PATCHFILE

## DESCRIPTION

**patch** reads a patch, the output of diff(1), and makes the changes
it describes to the files it names. It reads the patch from PATCHFILE,
from -i, or from standard input. A patch may hold changes to several
files, one after the other, with text before and between them that is
skipped (a mail's header, a commit message).

patch finds out the kind of each diff by itself: unified (`diff -u`),
context (`diff -c`), normal (plain diff) or an ed script (`diff -e`).
The file to change is ORIGFILE when it is given; otherwise patch takes
the name from the diff's header lines (`---` and `+++`, `***`, or an
`Index:` line): of the names that exist, the one with the fewest
directories, then the shortest. Without -p it leaves out the name's
directories, unless all of them exist relative to the current
directory; in a patch of `git diff` it drops the `a/` and `b/`. When
no name fits, it asks for one on /dev/tty.

Each piece of a diff, a *hunk*, is looked for at the lines it names
first, then further away (the offset is reported). If the lines around
it have changed, patch tries again ignoring up to FUZZ (2) lines of the
context at either end. A hunk that cannot be placed is written to a
reject file, FILE.rej, and the others are still applied.

When the first hunk does not apply but would apply the other way
round, the patch looks reversed or already applied: patch asks on
/dev/tty whether to assume -R (with no terminal to ask, the answer is
yes). -t assumes it, -N skips the patch, and -f does not look.

Before it changes a file, patch saves the original as FILE.orig
(unless --posix: then only with -b). A patch that creates a file
works on a missing one; one that empties a file removes it with -E.

This is OpenBSD's patch, a package on trinix (`/pkg/bin/patch`).

## OPTIONS

The options come before the files. The long names in parentheses are
taken too.

- **-b** (**--backup**): save FILE.orig before changing FILE.
- **-B** *PREFIX* (**--prefix**): name a backup PREFIX followed by the
  file's name.
- **-C** (**--check**, **--dry-run**): only check that the patch
  applies; change nothing.
- **-c**, **-e**, **-n**, **-u** (**--context**, **--ed**, **--normal**,
  **--unified**): take the patch as that kind of diff, without looking.
- **-D** *SYMBOL* (**--ifdef**): put the changes between `#ifdef SYMBOL`
  and `#endif` lines, keeping the old text under `#ifndef`.
- **-d** *DIR* (**--directory**): change to DIR first.
- **-E** (**--remove-empty-files**): remove files that are empty after
  the patch.
- **-F** *FUZZ* (**--fuzz**): the most lines of context to ignore (2).
- **-f** (**--force**): ask nothing: do not look for a reversed patch,
  skip a patch whose file is not found, and apply one whose `Prereq:`
  line does not match the file.
- **-i** *PATCHFILE* (**--input**): read the patch from PATCHFILE.
- **-l** (**--ignore-whitespace**): match blanks loosely: any run of
  blanks matches any other.
- **-N** (**--forward**): skip a hunk that looks reversed or already
  applied, instead of asking.
- **-o** *OUTFILE* (**--output**): write the result to OUTFILE, not over
  the file.
- **-p** *N* (**--strip**): remove N leading directories from the
  names in the patch; `-p0` keeps them all, `-p1` drops the first
  (`a/` of `diff -ru a b`).
- **-R** (**--reverse**): the patch was made the other way round: undo
  it.
- **-r** *REJFILE* (**--reject-file**): put the rejected hunks there,
  not in FILE.rej.
- **-s** (**--quiet**, **--silent**): say nothing but errors.
- **-t** (**--batch**): ask nothing: a reversed patch is applied with
  -R, a patch whose file is not found is skipped, and a `Prereq:` line
  that does not match is an error.
- **-V** *t* | *nil* | *never* | *none* (**--version-control**): how
  backups are named: numbered (`FILE.~1~`), numbered if numbered ones
  exist (nil), simple (FILE.orig; never), or none.
- **-v** (**--version**): print the version.
- **-z** *SUFFIX* (**--suffix**): the suffix of simple backups (.orig).
- **--posix**: as POSIX says: no backups without -b, and the file to
  change is the first of the old, new and `Index:` names that exists.

## EXIT STATUS

0 when every hunk applied; 1 when some were rejected; 2 when there was
trouble, or nothing in the input looked like a patch.

## ENVIRONMENT

- **TMPDIR**: where the temporary files go (/tmp).
- **SIMPLE_BACKUP_SUFFIX**: the suffix of simple backups (.orig).
- **PATCH_VERSION_CONTROL**, **VERSION_CONTROL**: the default of -V.
- **POSIXLY_CORRECT**: the same as --posix.

## FILES

- FILE.orig: the backup of FILE.
- FILE.rej: the hunks that did not apply.
- /tmp/patch*: temporary files, removed at the end.
- /dev/tty: where the questions are read from.

## EXAMPLES

    patch -p1 < changes.patch
    patch notes notes.patch
    patch -R -p1 < changes.patch         # take it back
    patch -C -p1 < changes.patch && echo applies

## STANDARDS

POSIX patch, with OpenBSD's additions (-B, -C, -E, -F, -f, -s, -t,
-V, -v, -z, --posix and the long names). On trinix the options do not mix
with the operands, and patch reads the file it changes into memory
rather than mapping it. A file name the patch gives (or that is typed
at "File to patch:") that is absolute or has a `..` part after -p is
refused, as OpenBSD's patch keeps to the current directory. It applies
what trinix's diff and other
systems' `diff -u`, `diff -c` and `git diff` write, but not git's
binary patches or renames. It is under the BSD and ISC licenses of
its sources (no GPL code).

## SEE ALSO

diff(1), ed(1), cmp(1), pkg(8)
