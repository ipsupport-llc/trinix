# MAN(7)

## NAME

man - how a manual page is written

## SYNOPSIS

    # NAME(S)

    ## NAME

    name, other - what it is, in one line

    ## SYNOPSIS
    ## DESCRIPTION
    ## OPTIONS
    ## EXIT STATUS
    ## ENVIRONMENT
    ## FILES
    ## EXAMPLES
    ## STANDARDS
    ## SEE ALSO

## DESCRIPTION

trinix's manual pages are Markdown, the language of the rest of its
documentation, shown by man(1) through mdv(1). A page is one file,
`manS/NAME.md`, in a section:

| section | what |
|---|---|
| 1 | commands |
| 2 | system calls |
| 3 | the library |
| 4 | devices |
| 5 | file formats |
| 7 | overviews |
| 8 | administration: commands for root, daemons |

Every page has the same shape, which tests/man/shape.py checks:

- The first line is `# NAME(S)`: the page's name in capitals and its
  section.
- `## NAME` holds one line, `names - text`: the names the page
  describes, separated by commas (the file's own name among them),
  and what they are. man -k searches these lines, and man finds a
  name that has no file of its own in them.
- `## SYNOPSIS` comes next: how the command is called, or the C
  declarations, in a code block. Square brackets enclose what may be
  left out, `...` what may repeat, capitals what you replace.
- `## DESCRIPTION` follows: what it does.
- Then, where they apply and in this order: `## OPTIONS` (a list,
  `- **-x** *ARG*: what it does`), `## EXIT STATUS` (for a system call
  or a function: its return value and errors), `## ENVIRONMENT`,
  `## FILES`, `## EXAMPLES`, `## STANDARDS` and `## SEE ALSO`, the
  last, a list of `name(S)`.
- A section of another name (the builtins of sh(1), the keys of a
  program, an upstream page's AUTHORS) may stand anywhere after
  DESCRIPTION and before SEE ALSO; `###` divides a section.

STANDARDS says what of POSIX the program or call does and leaves out,
and where trinix's version differs from what other systems have.

A page is written from the program's source and its own usage text,
not from another system's page: it says what trinix's version does.

## FILES

- `man/manS/NAME.md` in the source tree: the base's pages, installed
  in /usr/share/man/manS.
- The upstream ports' troff pages (a port's Makefile.trinix names them
  as NAME_MAN) are converted at build time by man/troff2md.py, with
  trinix's part (its STANDARDS: where the page comes from, its
  license, what trinix leaves out) from the file PAGE.trinix.md beside
  each.
- A package ships its pages: its recipe (pkg/recipes) has
  `file = share/man/manS/NAME.md SOURCE` and
  `link = share/man/manS/NAME.md`, and they appear in /pkg/share/man.

## STANDARDS

The sections and their order are those of the BSD and POSIX manuals;
the format, Markdown in place of troff's man and mdoc macros, is
trinix's own.

## SEE ALSO

man(1), mdv(1), intro(7)
