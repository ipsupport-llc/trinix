# SH(1)

## NAME

sh - the command interpreter

## SYNOPSIS

    sh [-efmnux] [+efmnux] [-i] FILE [ARG...]
    sh [-efmnux] [-i] -c COMMANDS [NAME [ARG...]]
    sh [-efmnux] [-i] [-s] [ARG...]

## DESCRIPTION

**sh** is trinix's own shell: it reads commands from a terminal, a
file or a string and runs them. It follows the POSIX shell language
in what it has, with dash as the reference for its tests; STANDARDS
lists what it leaves out. `help` prints a summary.

### Invocation

With a FILE operand, **sh** reads the whole file and runs it as a
script: `$0` is FILE and the ARGs are `$1`, `$2` and so on. FILE is
opened as given; it is not looked up in PATH. A first line `#!/bin/sh`
is an ordinary comment.

With **-c**, COMMANDS is the script; the first operand after it, if
any, becomes `$0` and the rest the positional parameters.

Otherwise, or with **-s**, or with `-` as the first operand, **sh**
reads commands from standard input, one complete command at a time,
and the operands are the positional parameters.

The shell is interactive when its standard input is a terminal (and
it was not given FILE or -c), or with **-i**. An interactive shell
edits lines (see "Line editing"), prints the prompts PS1 and PS2,
ignores SIGINT, SIGQUIT, SIGTSTP, SIGTTIN and SIGTTOU, and has job
control (see "Jobs"): each command line runs in a process group of its
own, which owns the terminal while it runs in the foreground, so that
Ctrl-C, Ctrl-\ and Ctrl-Z reach the command and not the shell.

### Startup files

An interactive shell whose argument zero starts with `-` is a login
shell (login(8) starts one so, and so do `su -` and init in
single-user mode). It runs `/etc/profile`, then
`$HOME/.profile`, then prints `/etc/motd` (or a one-line greeting when
there is none) and `/var/db/sysupdate/notice`, when there is one: a
newer base on the mirrors, or one waiting for a reboot (sysupdate(8)).
Other shells read no startup file.

### Grammar

A *simple command* is a list of words, optionally preceded by
assignments `NAME=value` and mixed with redirections. Words are
separated by blanks; the operators `; & | && || ( ) ;;` and the
redirection operators end a word without blanks. `#` at the start of
a word begins a comment to the end of the line. A backslash before a
newline joins two lines.

- **Pipeline**: `[!] command | command ...`. The commands run in
  parallel, each in a child process, standard output to the next
  one's standard input; the status is that of the last. `!` inverts
  it. Every stage runs in a child, builtins too, so `echo x | read v`
  does not set v in the shell.
- **And-or list**: `a && b` runs b if a succeeded, `a || b` if it
  failed; they group left to right with equal precedence.
- **List**: and-or lists separated by `;` or newlines run one after
  the other; one ended by `&` runs in the background (see below).

A newline may follow `|`, `&&` and `||`. The compound commands are:

    { LIST; }                          run LIST in this shell
    ( LIST )                           run LIST in a child shell
    if LIST; then LIST; [elif LIST; then LIST;]... [else LIST;] fi
    while LIST; do LIST; done
    until LIST; do LIST; done
    for NAME [in WORD...]; do LIST; done
    case WORD in [(]PATTERN[|PATTERN]...) LIST;; ... esac
    NAME() COMMAND                      define a function

`for` without `in` walks the positional parameters. `case` expands
WORD and compares it with each PATTERN in turn (patterns as in
"Pathname expansion", with quoted characters taken literally) and runs
the first matching LIST; the `;;` of the last item may be left out.
Redirections after a compound command apply to all of it.

A function runs in the current shell with its arguments as `$1`...;
the caller's positional parameters come back when it returns. Its
variables are the shell's (there are no local variables). A function
of the same name as a builtin hides the builtin, except a special
builtin (see BUILTINS).

**Background commands.** A command followed by `&` runs in a child
process; the shell does not wait for it. `$!` is its process id (for a
simple command, the id of the program itself). With job control it
is a job (an interactive shell prints its number and process id,
`[1] 42`), and its standard input stays the terminal (reading it stops the job, see
"Jobs"). Without job control (a script, unless `set -m`) its
standard input is `/dev/null`. `wait` waits for it.

### Jobs

Job control is on in an interactive shell, and in any shell after
`set -m` (or `sh -m`). Then every program, pipeline, subshell or
background list the shell starts is a *job*: its processes form one process group (setpgid(2)), and a job
in the foreground gets the terminal (tcsetpgrp(2)) until it ends or
stops; then the shell takes the terminal back.

- **Ctrl-Z** (the terminal's susp character, stty(1)) stops the job
  in the foreground. The shell prints it, as
  `[1]+  Stopped                 vi notes`, and goes on with the
  next command; the job's terminal modes are kept and the shell's own
  set again. A foreground job stops as a whole: when one of its
  processes stops while others still run, the shell sends SIGSTOP to
  the job's group. Ctrl-Z can come while a pipeline is still starting
  (its first command already reading the terminal), before a later
  command is in the group or takes SIGTSTP; without this that command
  would run on and the shell would wait for it.
- `jobs` lists the jobs: `Running`, `Stopped`, `Stopped (tty input)`
  or `Stopped (tty output)`, or how one ended: `Done`, `Exit N`,
  `Terminated`, `Killed`, `Segmentation fault`, ... A `+` marks the
  current job, `-` the one before it. In a pipeline or a subshell
  (`jobs -p | xargs kill`) it lists the shell's jobs as they were when
  the subshell started.
- `fg` brings a job to the foreground, giving it back its terminal
  modes and continuing it if it was stopped; `bg` continues a stopped
  job in the background. In a subshell they say "no job control". A
  stopped job's process that bg continues may still have to take the
  terminal it was about to take when it stopped; when that makes the
  foreground job stop for terminal input or output, the shell gives
  the terminal back to the foreground job and continues it.
- `kill %job` signals all of a job's processes; a stopped job also
  gets SIGCONT, so that it takes the signal (SIGTERM, SIGHUP...) at
  once. `wait %job` waits for a job. A child that is no job (started
  before `set -m`) and has ended while the shell waited for a job
  keeps its status for `wait PID` (the last 32 such); `wait` with no
  operand waits for those children too, unless only stopped jobs are
  left.
- A job in the background that reads the terminal is stopped by the
  terminal (SIGTTIN) until it is brought to the foreground; one that
  writes to it is stopped only when the terminal's `tostop` mode is
  set (SIGTTOU). See tty(4).
- Before each prompt the shell reports the background jobs that have
  ended or stopped since the last one, and forgets the ended ones.
- When an interactive shell ends, its stopped jobs are left in an
  orphaned process group; the kernel sends them SIGHUP and SIGCONT,
  which ends them unless they catch SIGHUP.

A job is named by a *job spec*:

| spec | job |
|---|---|
| `%N` | the job numbered N |
| `%+`, `%%`, `%` | the current job: the last one stopped or started in the background |
| `%-` | the job before the current one |
| `%STRING` | the job whose command starts with STRING |
| `%?STRING` | the job whose command contains STRING |
| PID | (jobs, wait) the job with that process |

A STRING that fits more than one job is an error ("ambiguous job").
A new job's number is one more than the highest in use (1 when there
is none); the shell keeps at most 32 jobs.

An interactive shell started in the background (`sh &`, also with
-m or -i) stops itself
with SIGTTIN until it is brought to the foreground, rather than take
the terminal from the job that has it (also when that job has just
ended and its shell has not taken the terminal back yet). A login
shell started by init takes the terminal at once; a shell in an
orphaned process group, where SIGTTIN does nothing, takes it after a
few tries.

A process of a job that was stopped before it took the terminal (see
Ctrl-Z above) takes it when `bg` continues it. The shell then takes the
terminal back when it next reads a command, instead of treating the
failed read as the end of its input.

### Quoting

- A backslash keeps the next character literal.
- Single quotes keep everything up to the next `'` literal.
- Double quotes keep everything literal except `$`, the backquote,
  and a backslash before `$`, the backquote, `"`, `\` or a newline;
  parameter, command
  and arithmetic expansions happen inside them, but no field splitting
  or pathname expansion.

A quoted empty string (`''`, `""`) is a field of its own.

### Parameters

Variables have names of letters, digits and `_`, not starting with a
digit. `NAME=value` sets one in the shell; `export` passes it to the
programs the shell starts. Every variable of the environment the shell
was started with is imported and exported, except IFS. Before a
command, `NAME=value cmd` gives NAME to that command only (before a
special builtin it stays set in the shell).

Positional parameters are `$1` to `$9`, and `${10}` and up. The
special parameters:

| parameter | value |
|---|---|
| `$0` | the name of the shell or script |
| `$#` | the number of positional parameters |
| `$@`, `$*` | all of them; `"$@"` gives one field each, `"$*"` one field joined by IFS's first character |
| `$?` | the status of the last command |
| `$$` | the shell's process id (a subshell keeps it) |
| `$!` | the process id of the last background command; unset before one |
| `$-` | the options that are on: e f i n u x |

### Expansions

Words are expanded in this order: tilde, parameter, command
substitution and arithmetic (left to right), field splitting,
pathname expansion, quote removal. Assignments, redirection targets
and the word of `case` are expanded without splitting or globbing.

**Tilde.** A word that is `~` or starts with `~/` begins with HOME
(`/` if HOME is unset). `~user` is not expanded.

**Parameters.** `$NAME` or `${NAME}`, and the forms below, where WORD
is expanded only when it is used. With the colon, an empty value
counts as unset; without it only an unset one does.

| form | gives |
|---|---|
| `${P:-WORD}` | WORD if P is unset or empty, else P |
| `${P:=WORD}` | the same, and P is set to WORD |
| `${P:?WORD}` | P, or an error with WORD as the message |
| `${P:+WORD}` | WORD if P is set and not empty, else nothing |
| `${#P}` | the length of P in characters (`${#@}`: the count) |
| `${P%PAT}`, `${P%%PAT}` | P without its shortest or longest suffix matching PAT |
| `${P#PAT}`, `${P##PAT}` | P without its shortest or longest prefix matching PAT |

Any other form is a "bad substitution" error.

**Command substitution.** `$(LIST)`, and LIST between backquotes, run
LIST in a
child shell and are replaced by its output, trailing newlines
removed. A command that is only assignments takes the status of its
last substitution.

**Arithmetic.** `$((EXPR))` is replaced by the value of EXPR, an
integer expression of decimal numbers, variable names (an unset one
is 0), `( )`, unary `- + !`, `* / %`, `+ -`, `< <= > >=`, `== !=`,
`&&` and `||`, in C's precedence. Parameters and command substitutions in
EXPR are expanded first, so `$x` works too. Values are a `long`: 27 trits
(about ±3.8·10^12) on trivm, 64 bits on riscv64. Division by zero is
an error.

**Field splitting.** The results of unquoted expansions are split
into fields at the characters of IFS (space, tab and newline when
IFS is unset). IFS white space at the ends is dropped and runs of it
are one separator; any other IFS character ends a field each time.
Text written literally in the command is never split. An unquoted
expansion that is empty disappears.

**Pathname expansion.** Unless `set -f` is on, a field with an
unquoted `*`, `?` or `[` is a pattern and is replaced by the file
names it matches, sorted. `*` matches any string, `?` any character,
`[abc]` and `[a-z]` one of a set, `[!...]` or `[^...]` one not in it.
A name beginning with `.` matches only a pattern whose component
begins with `.`; a `/` is matched only by a `/`. A pattern that
matches nothing is left as it is.

### Redirections

A redirection may be preceded by a descriptor number N (default 0
for input forms, 1 for output forms); the target word is expanded.

| redirection | does |
|---|---|
| `[N]<FILE` | open FILE for reading |
| `[N]>FILE` | create or truncate FILE for writing |
| `[N]>>FILE` | open FILE for appending, creating it |
| `[N]<>FILE` | open FILE for reading and writing, creating it |
| `[N]>&M`, `[N]<&M` | make N a copy of descriptor M |
| `[N]>&-`, `[N]<&-` | close N |
| `[N]<<WORD` | a here-document |
| `[N]<<-WORD` | a here-document, leading tabs removed |

Redirections apply from left to right. On a builtin, a function or a
compound command they last for that command and the shell's own
descriptors come back after it; `exec` with redirections and no
command makes them permanent.

**Here-documents.** The lines after the command, up to a line that is
exactly WORD, are the input. If any part of WORD is quoted, the text
is taken literally; otherwise parameter, command and arithmetic
expansions happen in it and a backslash quotes only `$`, the backquote, `\`
and a newline. The text goes through a temporary file in /tmp, removed
at once.

### Line editing and history

An interactive shell on a terminal edits the line in raw mode and
restores the terminal before running a command.

| key | does |
|---|---|
| Left, Right, Ctrl-B, Ctrl-F | move by one character |
| Home, End, Ctrl-A, Ctrl-E | go to the start or the end |
| Backspace, Ctrl-H | delete the character before the cursor |
| Delete | delete the character under the cursor |
| Ctrl-D | the same; on an empty line, end of input (the shell exits) |
| Ctrl-K | delete to the end of the line |
| Ctrl-U | delete to the start of the line |
| Ctrl-W | delete the word before the cursor |
| Ctrl-L | clear the screen |
| Ctrl-C | drop the line |
| Up, Down | the previous or next line of the history |
| Tab | complete; a second Tab lists the choices |

Tab completes the word before the cursor: the first word of a command
from the reserved words, the builtins and the programs in PATH; a
word starting with `$` from the variable names; any other word as a
path (`~/` included). Directories get a `/`, a single match a space.
Long lines wrap at the terminal width. Inserting or deleting text
redraws from the change onward. A paste with several lines submits
each line in turn. Commands that read the terminal can consume
subsequent pasted input.

Each line entered is added to the history, except an empty line or a
repeat of the previous one. The last 200 are kept in memory; every
line is also appended to `$HOME/.sh_history`, which an interactive
shell reads when it starts. `history` lists them.

### Prompts

PS1 is printed before each command (default `\w\$ `), PS2 before a
continuation line (default `> `). They are not expanded like words;
these backslash escapes are replaced:

| escape | becomes |
|---|---|
| `\u` | the user name |
| `\h`, `\H` | the host name, up to its first dot; the whole name |
| `\w`, `\W` | the working directory, with HOME shown as `~`; its last component |
| `\$` | `#` for root, else `$` |
| `\t`, `\d` | the time `HH:MM:SS`; the date `Mon Jan 01` |
| `\n`, `\e`, `\\` | newline; ESC; a backslash |
| `\s`, `\v`, `\!` | `sh`; the kernel release; the next history number |
| `\[`, `\]` | nothing: they mark the start and end of invisible text such as colour codes |

Escape sequences (`\e[...m`) do not count toward the prompt's width.

### Errors in scripts

Error messages are `NAME: line N: message` on standard error, NAME
being the script (`sh` without one). A shell that is not interactive,
and any child shell:

- stops at a syntax error, after running the commands before it, with
  status 2 (reading standard input it skips the bad command instead);
- exits with status 2 at an expansion error: `${P?}`, a bad
  substitution, bad arithmetic, an unset parameter under `set -u`;
- exits with status 2 when an assignment fails (to a readonly
  variable) or a redirection fails on a special builtin
  (`exec 2>/no/such/dir/log`);
- exits with 127 or 126 when `exec PROG` cannot run PROG.

An interactive shell reports these and goes on.

## OPTIONS

The options e, f, m, n, u and x may also be set and cleared with `set`
(see BUILTINS); `+` in place of `-` turns one off.

- **-c** *COMMANDS*: run COMMANDS instead of a file or standard input.
- **-i**: interactive, whatever standard input is.
- **-m**: job control, as an interactive shell has it (see "Jobs"). A
  script with -m puts its commands in process groups of their own and
  can use `fg`, `bg` and %job; it does not take the terminal unless it
  is in the terminal's foreground group.
- **-s**: read commands from standard input; all operands are
  positional parameters.
- **-e**: exit as soon as a command fails: a simple command, a
  pipeline or a subshell with a nonzero status ends the shell with that
  status, except in the condition of `if`, `while` or `until`, on the
  left of `&&` or `||`, or after `!`. It holds inside `$(...)` too.
- **-f**: no pathname expansion.
- **-n**: read commands without running them (a syntax check); an
  interactive shell ignores it.
- **-u**: expanding an unset parameter is an error.
- **-x**: before running a simple command, print it after expansion
  on standard error, after a `+` and a space.

## BUILTINS

These run inside the shell. The special builtins, `:`, `.`, `break`,
`continue`, `eval`, `exec`, `exit`, `export`, `readonly`, `return`,
`set`, `shift` and `unset`, differ from the others in that assignments before them stay in the shell, a
function cannot hide them, and a failing redirection or assignment
ends a script.

- **:** [*ARG*...], **true**: do nothing, status 0.
- **false**: status 1.
- **.** *FILE*, **source** *FILE*: read FILE and run its commands in
  this shell; FILE is opened as given (no PATH search), other operands
  are ignored. The status is that of the last command.
- **alias** [*NAME*[=*VALUE*]...]: with no operands list every alias
  as `alias NAME='VALUE'`; with `NAME=VALUE` define one; with NAME
  show one. When the first word of a simple command is an alias,
  written without quotes or `$`, it is replaced by VALUE followed by
  the command's other words. An alias is not expanded again inside its
  own value, so `alias ls='ls -F'` works. At most 64 aliases.
- **unalias** *NAME*..., **unalias -a**: remove the named aliases, or
  all of them.
- **break** [*N*], **continue** [*N*]: leave the innermost N loops (1
  by default), or go on to the next round of the Nth one. An error
  outside a loop.
- **cd** [*DIR*], **cd -**: change the working directory to DIR, to
  HOME (else `/`) without an operand, or to OLDPWD with `-`. Sets PWD
  and OLDPWD. There is no CDPATH and no -L or -P.
- **echo** [**-n**] [*ARG*...]: print the ARGs separated by spaces and
  a newline (none with -n). Backslashes are printed as they are.
- **eval** [*ARG*...]: join the ARGs with spaces and run the result as
  commands in this shell.
- **exec** [*COMMAND* [*ARG*...]]: replace the shell with COMMAND,
  found in PATH; assignments before exec go into its environment.
  Without COMMAND, the redirections of the exec line stay in effect
  for the shell.
- **exit** [*N*]: exit with status N, or with the last command's
  status.
- **export** [**-p**] [*NAME*[=*VALUE*]...]: mark the NAMEs to be passed
  to the programs the shell runs, setting them when a VALUE is given.
  `export NAME` with NAME unset marks it and leaves it unset. Without
  NAMEs, list the exported variables as `export NAME='VALUE'`.
- **readonly** [**-p**] [*NAME*[=*VALUE*]...]: the same, making the
  NAMEs unchangeable: setting or unsetting one is an error.
- **help**: a summary of the syntax, the builtins and the keys.
- **history**: list the history, numbered.
- **printf** *FORMAT* [*ARG*...]: print the ARGs under FORMAT, which
  takes `%s %b %c %d %i %x %X %o %e %E %f %F %g %G %%` with flags
  (`- + space 0 #`), widths and precisions, and the escapes `\\`,
  `\a`, `\b`, `\e`, `\f`, `\n`, `\r`, `\t`, `\v` and `\NNN` (octal,
  one to three digits); a backslash before any other character gives
  that character. `%b` prints its ARG with those escapes replaced
  (octal there is `\0NNN`), and a `\c` in it ends the output. Missing ARGs are empty strings or 0; a number is
  read from the start of its ARG (0 if there is none). While ARGs remain, FORMAT is used again.
- **read** [**-r**] [**-p** *PROMPT*] [*NAME*...]: read a line from
  standard input. Without -r a backslash quotes the next character and
  a backslash before a newline continues the line. The line is split at
  spaces and tabs (not IFS): each NAME gets one word, the last NAME the
  rest of the line; with no NAME it goes to REPLY. -p prints PROMPT on
  standard error first. The status is 1 at end of file with nothing
  read. A line holds at most 2047 characters.
- **return** [*N*]: return from a function with status N, or the last
  command's.
- **set** [**-efmnux**] [**+efmnux**] [**--**] [*ARG*...]: turn the options
  of OPTIONS on (-) or off (+). ARGs, or anything after `--` (even
  nothing), replace the positional parameters. Without operands, list
  every variable as `NAME='VALUE'`.
- **shift** [*N*]: drop the first N positional parameters (1 by
  default); an error if there are fewer than N.
- **test** *EXPR*, **[** *EXPR* **]**: evaluate EXPR; status 0 if it is
  true, 1 if false, 2 on a missing `]`. EXPR is built from:
  - `-n S`, `-z S`: S is not empty, empty; a lone `S`: S is not empty;
  - `S1 = S2` (also `==`), `S1 != S2`: the strings are equal, differ;
  - `N1 -eq N2`, `-ne`, `-lt`, `-le`, `-gt`, `-ge`: integer
    comparisons;
  - `-e F`: F exists; `-f F`, `-d F`, `-c F`: it is a regular file, a
    directory, a device; `-h F`, `-L F`: a symbolic link; `-s F`: it
    is not empty;
  - `-r F`, `-w F`, `-x F`: F exists (they do not check permissions);
  - `-t N`: descriptor N is a terminal;
  - `! EXPR`, `( EXPR )`, `EXPR -a EXPR`, `EXPR -o EXPR`.
- **command** [**-p**] [**-v** | **-V**] *NAME* [*ARG*...]: with **-v**,
  print how each NAME would run (its alias as `alias` shows it, the name
  of a function or builtin, or the program's path), exit status 1 if one
  is not found; **-V** says it in words, as **type**. Without them, run
  NAME as a builtin or a program, never a function of that name.
- **type** *NAME*...: say whether each NAME is a builtin or the path
  of the program PATH finds; status 1 if one is not found. Functions,
  aliases and reserved words are not recognized.
- **ulimit** [**-H** | **-S**] [**-a** | **-c** | **-f** | **-n**]
  [*N* | **unlimited** | **hard** | **soft**]: show or set a resource
  limit: -c core files (0 turns them off, any other value on: the
  kernel keeps no size), -f the size of a file (in blocks; the default
  resource), -n the number of open files. -a
  shows them all. -H is the hard limit, -S the soft one; setting
  without either sets both. `hard` and `soft` stand for the current
  hard and soft values. trinix has no file size limit: -f can only be
  `unlimited`.
- **umask** [*MODE*]: print the file creation mask as four octal
  digits, or set it to the octal MODE.
- **unset** [**-v**] *NAME*...: remove the variables. A readonly one
  is an error. Functions cannot be removed: `unset -f f` removes the
  variable f.
- **wait** [*PID* | *%JOB*...]: wait for the given children or jobs,
  the status being that of the last (127 if one is not a child or no
  job; 128 + the signal for a job that stopped); without operands wait
  for all of them, status 0. With job control, a job's status comes
  from the job table, and the ended jobs are forgotten.
- **jobs** [**-l** | **-p**] [*%JOB*...]: list the jobs, or those
  named: `[N]+  State  command`. -l adds each job's process group id,
  -p prints only that. Ended jobs are listed once and then forgotten.
- **fg** [*%JOB*]: print the job's command, bring it to the foreground
  (the current job by default), continue it, and wait for it; the
  status is the job's.
- **bg** [*%JOB*...]: continue stopped jobs in the background (the
  current one by default), printing `[N]+ command &` for each.
- **kill** [**-s** *SIG* | **-***SIG*] *%JOB* | *PID*...: with a %job among
  the operands kill is the shell's: it sends SIG (TERM by default; a
  name with or without `SIG`, or a number) to each job's process group,
  and SIGCONT after it to a stopped job. Without a %job, and for `kill
  -l`, /bin/kill (kill(1)) runs.

## EXIT STATUS

The status of the last command run; 2 for a syntax error or an
expansion error; 127 when FILE cannot be read. A command's status is
0 to 255 as it exits, 128 + N when signal N killed it, 128 + N when
signal N stopped it (with job control), 127 when it was not found and
126 when it could not be run. The shell prints a line
on standard error for a command killed by SIGKILL, SIGSEGV, SIGFPE,
SIGILL, SIGTERM, SIGQUIT or SIGABRT, such as `Killed` or
`Segmentation fault (core dumped)`.

## ENVIRONMENT

- **HOME**: the default of `cd`, the value of `~`, where `.profile`
  and `.sh_history` are.
- **PATH**: the directories searched for commands.
- **IFS**: the field separators; not taken from the environment.
- **PS1**, **PS2**: the prompts.
- **OLDPWD**, **PWD**: set by `cd`.
- **REPLY**: set by `read` without a NAME.

## FILES

- `/etc/profile`: run by login shells; sets PATH, PS1, PS2 and the
  umask.
- `$HOME/.profile`: run by login shells after it.
- `/etc/motd`: printed by login shells.
- `/var/db/sysupdate/notice`: printed by login shells after it.
- `$HOME/.sh_history`: the history of interactive shells.
- `/tmp/.sh.*`: the short-lived directories of here-documents.

## EXAMPLES

    for f in *.c; do cc -c "$f" || exit 1; done
    n=0; while [ $n -lt 3 ]; do n=$((n + 1)); done; echo $n
    name=${file##*/}; dir=${file%/*}
    sh -c 'echo "$0 has $# arguments"' prog a b
    cat <<EOF >greeting
    Hello, $LOGNAME, it is $(date).
    EOF
    case $1 in -v|--verbose) v=1;; *) v=0;; esac

## STANDARDS

**sh** implements a subset of the POSIX shell command language;
where it has a feature, dash's behaviour is the reference for its
tests. Not there:

- the builtins `trap`, `getopts`, `command`, `times`, `hash`, `fc`
  and `local` (a script cannot catch signals); `kill` is the shell's
  only with a %job, otherwise /bin/kill;
- `set -o`, and the options -a, -b, -C, -h and -v; `>|` and
  noclobber; `$-` does not show `m`;
- in job control: `jobs -l` and `-p` give each job's process group id
  rather than every process's id; there is no `disown`, no
  `suspend`, and `-b` (reporting a job's end at once);
- the variables LINENO, PPID, ENV, PS4, CDPATH, OPTIND and OPTARG;
- `~user`; in arithmetic, assignment operators, bit operators, `?:`
  and octal and hexadecimal constants;
- character classes (`[[:alpha:]]`) in patterns, and `;&` in `case`;
- in `test`, -b, -p, -S, -u, -g, -k, -nt, -ot, -ef, and `<` and `>` on
  strings; -r, -w and -x only test that the file exists;
- `read` splits at spaces and tabs only; `echo` does no escapes; `unset -f`; `umask -S`;
  `cd -L` and `-P`.

**read -p**, **source** and the prompt escapes are bash's; `==` in
`test` is accepted. On trivm a character is one Unicode code point,
so `${#P}`, the editor and patterns count code points; on riscv64
text is UTF-8: patterns and `${#P}` count bytes, the line editor
whole characters.

## SEE ALSO

test(1), echo(1), printf(1), env(1), kill(1), stty(1), ps(1), su(1),
login(8), passwd(5), setpgid(2), tcsetpgrp(2), tty(4), intro(7)
