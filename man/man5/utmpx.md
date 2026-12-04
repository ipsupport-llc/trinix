# UTMPX(5)

## NAME

utmpx - the login records: who is logged in, in /var/run/utmpx

## SYNOPSIS

    /var/run/utmpx

    #include <utmpx.h>

    struct utmpx {
        short ut_type;                  /* EMPTY ... DEAD_PROCESS */
        pid_t ut_pid;                   /* the session's process: its shell */
        char ut_line[32];               /* the terminal without /dev/: console, pts/0 */
        char ut_id[4];                  /* the line's last four characters, not terminated */
        char ut_user[32];               /* the user's name (ut_name is the same) */
        char ut_host[64];               /* where from: the client's address, "" on the console */
        struct timeval ut_tv;           /* when the record was written */
    };

    void setutxent(void);
    struct utmpx *getutxent(void);
    struct utmpx *getutxid(const struct utmpx *u);
    struct utmpx *getutxline(const struct utmpx *u);
    struct utmpx *pututxline(const struct utmpx *u);
    void endutxent(void);

## DESCRIPTION

/var/run/utmpx says who is logged in. It is an array of `struct
utmpx` records, laid out as the machine has the structure in memory
(trytes on trivm, bytes on riscv64), with no header: a file of one
machine is not read on the other. The strings are padded with zeros;
a field that is full has no terminating zero.

`ut_type` is what the record is:

| ut_type | value | what |
|---|---|---|
| EMPTY | 0 | nothing |
| RUN_LVL | 1 | a change of run level (not written) |
| BOOT_TIME | 2 | the system's boot |
| NEW_TIME, OLD_TIME | 3, 4 | a change of the clock (not written) |
| INIT_PROCESS | 5 | a process init started (not written) |
| LOGIN_PROCESS | 6 | a line waiting for a login (not written) |
| USER_PROCESS | 7 | a session: a user logged in on `ut_line` |
| DEAD_PROCESS | 8 | a session that has ended |

There is one record for each terminal line that has had a session
since the boot, kept in place: a new session on a line takes the
line's record over, so the file stays small. Who writes:

- **init**(8), at boot once / is mounted read-write: a new file with
  one BOOT_TIME record;
- **login**(8), before it becomes the user's shell: USER_PROCESS for
  its terminal (`console`), with the user's name and its own pid,
  which is then the shell's;
- **init**, when that shell ends: the record becomes DEAD_PROCESS;
- **dropbear**(8), for an ssh session with a pty: USER_PROCESS for
  `pts/N`, with the client's address in `ut_host`, and DEAD_PROCESS
  when it ends. A command run without a pty (`ssh host cmd`) gets no
  record.

who(1) reads the file.

### The functions

libc's <utmpx.h> reads and writes the file through one descriptor that
stays open between calls:

- **getutxent** returns the next record, or a null pointer at the end
  of the file or when the file cannot be read;
- **setutxent** goes back to the first record, **endutxent** closes
  the file;
- **getutxid** reads on from the current record to the next one with
  the same identity as *u*: for RUN_LVL, BOOT_TIME, NEW_TIME and
  OLD_TIME a record of the same type; for the four process types a
  record of any of them with the same `ut_id`;
- **getutxline** reads on to the next LOGIN_PROCESS or USER_PROCESS
  record whose `ut_line` is *u*'s;
- **pututxline** writes *u* over the first record of the file that
  getutxid would find from the start, or adds it at the end when there
  is none, and returns a copy of what it wrote. It needs write
  permission on the file, which only root has, and makes the file if
  it is missing.

The records these return live in a static buffer that the next call
overwrites. pututxline holds flock(2)'s exclusive lock on the file
from its search to its write, so two writers that both add a record
at once do not write it in the same place; the readers take no lock,
as each read is of one whole record.

## EXIT STATUS

getutxent, getutxid, getutxline and pututxline return a null pointer
when there is no such record or the file cannot be read or written.

## FILES

- /var/run/utmpx: the records; mode 644, owned by root.

## STANDARDS

The structure and the functions are POSIX.1's (XSI), with the field
sizes and type values Linux has. There is no wtmpx: what ended before
the last boot is not kept (no last(1)), and the records of a line
replace each other. RUN_LVL, NEW_TIME, OLD_TIME, INIT_PROCESS and
LOGIN_PROCESS are defined but never written. There is no
utmpxname, updwtmpx or the older utmp interface.

## SEE ALSO

who(1), login(8), init(8), dropbear(8), runlevel(8)
