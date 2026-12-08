# The shell and everyday work

## The manual

`man` is the first place to look: every command, system call and file
format of the base has a page, and so do the packages.

    man ls              # a command
    man sh              # the shell, its builtins among it
    man 2 read          # a system call, not a command of the name
    man -k password     # the pages whose summary line has the word
    man intro           # the commands by topic; man 7 intro, the sections

Pages are shown laid out for the window, like mdv's (Space and b page,
/ searches, q quits); through a pipe they come out as text. Each page
says what of POSIX the command does and what trinix's version leaves
out. The pages are Markdown in /usr/share/man, the packages' in
/pkg/share/man; man(7) describes their shape.

## sh

The shell is trinix's own POSIX-style sh. `help` prints a summary of
what it understands, `man sh` all of it. In short:

- pipes, lists and groups: `a | b`, `a && b`, `a || b`, `a; b`, `a &`,
  `( list )`, `{ list; }`;
- `if`, `while`, `until`, `for`, `case`, functions `name() { ...; }`;
- variables and expansions: `$VAR`, `${VAR:-default}`, `${#VAR}`,
  `$(command)`, `$((1 + 2))`, `~`, globs `* ? [a-z]`, quotes;
- redirections: `<`, `>`, `>>`, `<>` (read and write), `2>`, `2>&1`,
  here-documents `<<EOF` and `<<-EOF` (leading tabs stripped);
- line editing: Tab completes (twice lists the choices), Up and Down
  walk the history (kept in ~/.sh_history), ^A ^E ^U ^K ^W ^L;
- the prompt is `PS1`, set in /etc/profile (`\u \h \w \W \$ \t`).

Ctrl-C interrupts the program in the foreground.

`timeout 30 command args` limits a command to 30 seconds. `timeout -k
2s 1m command` sends TERM after a minute, then KILL after two more
seconds if needed. A timed-out command returns 124 (137 after KILL);
otherwise its exit status is kept. See timeout(1).

### Jobs

An interactive shell has job control (a script can turn it on with
`set -m`). Every command line runs as a job: its programs form one
process group, which gets the terminal while it runs in the
foreground.

- `command &` starts a job in the background; the shell prints its
  number and process id, `[1] 42`. `$!` is the pid.
- Ctrl-Z stops the job in the foreground: `[1]+  Stopped  vi notes`.
  The terminal gets back the modes the shell had; `fg` sets the job's
  own again.
- `jobs` lists the jobs (`-l` with their process group ids, `-p` only those ids):
  Running, Stopped, or how one ended (Done, Exit 3, Terminated...).
- `fg [%job]` brings a job to the foreground (and continues it if it
  was stopped); `bg [%job]` continues a stopped one in the background.
- `kill [-s SIG | -SIG] %job` signals the whole job (a stopped job
  also gets SIGCONT, so it takes SIGTERM at once); `kill -l` lists the
  signal names. `wait %job` waits for a job and gives its status.
- A job is named by `%1` (its number), `%+` or `%%` (the current one:
  the last stopped or started in the background), `%-` (the one
  before), `%vi` (the job whose command starts with vi) or `%?notes`
  (whose command contains notes).
- A background job that reads the terminal stops (`Stopped (tty
  input)`) until you bring it to the foreground. Its output goes to
  the terminal unless the terminal's `tostop` mode is set; then it
  stops when it writes (`Stopped (tty output)`).
- The shell reports a background job that ended or stopped before the
  next prompt.
- When the shell leaves, its stopped jobs get SIGHUP and SIGCONT (the
  kernel does it, as POSIX says for orphaned process groups), so they
  end.
- `ps` shows a stopped process with state `T`.

At login sh reads /etc/profile, then ~/.profile.

### Variables and scripts

sh follows POSIX here, as dash does:

- A variable is the shell's own until `export NAME` (or `export
  NAME=value`); only exported ones reach the programs it starts.
  `export NAME` without a value marks NAME and leaves it unset if it
  was. `readonly NAME` makes a variable unchangeable.
- `NAME=value command` gives that one command NAME and leaves the
  shell's NAME as it was; before `exec PROG` it is PROG's environment.
- `sh -c 'commands' a b`: `$0` is `a`, `$1` is `b`.
- `${10}` and up reach the tenth argument on.
- `set -u` makes an unset variable an error, `set -f` turns globs off,
  `set -n` reads commands without running them (a syntax check),
  `set -e` ends the script at the first failing command, inside
  `$(...)` too.
- A script (a shell that is not interactive) ends with status 2 at an
  expansion error (`${x?}`, bad arithmetic, an unset variable under
  `set -u`) and at a failed redirection or assignment of a special
  builtin (`exec 2>/no/such/dir/log` ends the script on that line); a
  failed `exec PROG` ends it with 127 (not found) or 126.
- A background job in a script (without `set -m`) reads /dev/null, not
  the terminal.
- IFS starts as space, tab, newline; a value in the environment is
  not taken.

## The commands

`ls /bin` shows them all, `man intro` sorts them by topic. Most of the usual ones come from sbase
(suckless's Unix userland): cat, cp, mv, rm, ls, mkdir, find, grep,
sed, sort, uniq, wc, head, tail, cut, tr, xargs, tar, date, du, od,
sha256sum, getconf (`getconf ARG_MAX`, `getconf NAME_MAX /`) and
the rest; awk, diff and patch are packages that every new disk has
(chapter 11). trinix's own programs cover what is particular to the
system:

| command | what |
|---|---|
| ps, top (also `htop`) | processes; top shows every hart, memory and disk (q quits) |
| more (also `less`) | page through files or piped input; h lists the keys |
| df, du | disk space |
| uptime, nproc | time since boot and load; the number of harts |
| id, su, passwd, adduser | users (chapter 4) |
| service, sysrc | services (chapter 5) |
| dmesg, sysctl | the kernel's messages; kernel settings (chapter 9) |
| ifconfig, route, ping, nc, netstat, wget | the network (chapter 6) |
| cc, make, ty, tdb | programming and debugging (chapter 7) |
| tnn, trilm | neural networks (chapter 8) |
| who | who is logged in: on the console, and over ssh with the host it came from (`who -b` the boot time, `who am i` yourself) |
| stty | the terminal's settings: `stty -a` shows them all, `stty -echo` or `stty intr ^X` changes one, `saved=$(stty -g)` and `stty $saved` puts them back, `stty sane` resets them |
| pr | files set in pages with a header and page numbers, or in columns: `pr -3 -t FILE`, `pr -m A B` side by side, `pr -n` numbers the lines |

## Editors, the file manager and the reader

- `vi` is neatvi: vi with the usual commands, UTF-8 aware.
- `kilo` is a small editor with Ctrl-S to save and Ctrl-Q to quit.
- `deco` is a two-panel file manager in the style of Midnight
  Commander. F1 is its help, the bar at the bottom shows what the
  other function keys do, F10 opens or closes the menu, Tab switches
  panels. It opens `.md` files with mdv.
- `mdv FILE.md` reads documentation written in Markdown, laid out for
  the terminal: headings, lists, code and tables with borders, wrapped
  at the window's width. Space and b page, j and k scroll, / searches,
  h lists the keys, q quits. Without a terminal (`mdv x.md | grep ...`)
  it prints the laid-out text.

## Text and characters

On trivm a character is a tryte, and text is one Unicode code point
per character: non-Latin text works in the shell, the editors and the
file names. Files you copy in from the host as text (`tfs put`) are
converted from UTF-8; byte files (`tfs putb`) keep one byte per
character. On binary machines (riscv64) text is UTF-8 bytes, as on
the host (chapter 10).

## Other programs

- `sqlite3 FILE` is SQLite's shell; the database file is SQLite's own
  format, which the host's sqlite3 reads too.
- `gzip`, `bzip2`, `tar` pack and unpack, compatible with the host's.
- `screen` runs programs in windows that keep going when you detach:

      screen -S work              # a session called work; ^A ? lists the keys
      screen -ls                  # the sessions
      screen -r work              # back into it; ^A d detaches

  ports/screen/TRINIX.md has the details.
- `cal`, `dc`, and arithmetic in the shell with `$((...))` and `expr`.
