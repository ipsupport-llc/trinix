# SQLITE3(1)

## NAME

sqlite3 - the SQLite command-line shell

## SYNOPSIS

    sqlite3 [OPTION...] [DATABASE [SQL...]]

## DESCRIPTION

**sqlite3** opens DATABASE, an SQLite database file (made when it does
not exist), or a temporary database in memory when there is none, and
runs SQL statements and the shell's own dot commands. With SQL
arguments it runs them and exits; otherwise it reads standard input:
on a terminal it prompts (`sqlite>`) and shows the results, from a
file or a pipe it runs what comes.

A statement ends with a semicolon and may span lines. A line that
starts with a dot is a command of the shell, not SQL.

Before anything else it reads ~/.sqliterc (or
$XDG\_CONFIG\_HOME/sqlite3/sqliterc), when there is one: dot commands
and SQL to run at every start.

The database file is SQLite's own format, which other systems' SQLite
reads and writes too. Locks are fcntl(2) record locks and
transactions use the rollback journal, so several processes can use
one database file.

## OPTIONS

The most used of the shell's options; `sqlite3 -help` lists them all.

- **-bail**: stop at the first error.
- **-batch**, **-interactive**: read standard input as a file or as a
  terminal, whatever it is.
- **-cmd** *COMMAND*: run COMMAND before reading standard input.
- **-init** *FILE*: read FILE instead of ~/.sqliterc; **-noinit**
  reads none.
- **-csv**, **-line**, **-list**, **-column**, **-table**, **-box**,
  **-markdown**, **-json**, **-html**, **-quote**, **-tabs**: the output
  mode, as `.mode` sets it.
- **-header**, **-noheader**: column names on or off.
- **-separator** *SEP*: the column separator of list mode (`|`).
- **-nullvalue** *TEXT*: how NULL is shown (as nothing by default).
- **-readonly**: open the database read-only.
- **-echo**: print each input before it runs.
- **-version**: print SQLite's version.

## COMMANDS

A few of the dot commands; `.help` lists the others.

- **.tables** [*PATTERN*]: the tables.
- **.schema** [*PATTERN*]: the CREATE statements.
- **.mode** *MODE*: the output mode (list, csv, column, table, box,
  line, json, markdown, ...).
- **.headers on**|**off**: column names on or off.
- **.import** *FILE* *TABLE*: load rows from a CSV or other file.
- **.dump** [*TABLE*]: the database as SQL text.
- **.read** *FILE*: run the SQL and commands in FILE.
- **.output** [*FILE*], **.once** *FILE*: send the output to FILE (for
  good, or for the next statement); `.output` alone goes back to
  standard output.
- **.open** *FILE*: close the database and open FILE.
- **.backup** *FILE*, **.restore** *FILE*: copy the database to or
  from FILE.
- **.quit**, **.exit**: leave.

## EXIT STATUS

0 when all went well; not 0 (mostly 1) when the database could not
be opened, or after an error in SQL given as arguments or read from a
file or a pipe.

## ENVIRONMENT

- **HOME**: where ~/.sqliterc is.
- **XDG\_CONFIG\_HOME**: where else to look for the startup file.

## FILES

- `~/.sqliterc`: run at every start.
- `DATABASE-journal`: the rollback journal, beside the database while
  a transaction writes.

## EXAMPLES

    sqlite3 shop.db 'create table item(name text, price real)'
    sqlite3 shop.db "insert into item values ('pen', 1.5)"
    sqlite3 -header -column shop.db 'select * from item'
    sqlite3 /pkg/db/pkg.sqlite .tables
    sqlite3 shop.db .dump > shop.sql

## STANDARDS

Not in POSIX. This is SQLite 3.54.1's own shell, unchanged, built for
trinix without the write-ahead log (journal\_mode=WAL fails), without
loadable extensions (.load) and without threads; there is no command
history or line editing beyond the terminal's own. SQLite is in the
public domain.

On trivm SQLite runs on trytes and words: REAL arithmetic is ternary
(about 71 bits), rounded to the nearest IEEE double when a value is
stored or printed, so results print as elsewhere except where the
exact result is a tie between two doubles (0.1+0.2 prints 0.3). SQLite
takes text as UTF-8 bytes while a trinix text file holds a code point
per character: ASCII is the same both ways, other characters pass
through as their code points, not as UTF-8. The box mode draws its
lines in UTF-8, which the console then shows as bytes; list, csv and
the other plain modes are not affected. On
riscv64 text is UTF-8 throughout.

## SEE ALSO

pkg(8), fcntl(2), flock(1)
