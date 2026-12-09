/* utmpx.h - who is logged in: the login records in /var/run/utmpx
 * (os/lib/utmpx.c, docs/OS.md "Login records").
 *
 * The file is an array of struct utmpx, as the machine lays it out in
 * memory (trytes on trivm, bytes on riscv64), one record per terminal
 * line. Writers: login (the console), dropbear's session code (each
 * ssh pty) and init, which empties the file at boot (one BOOT_TIME
 * record) and marks a console session DEAD_PROCESS when its shell
 * exits; dropbear does that for its own sessions. Readers: who.
 *
 * pututxline replaces the record getutxid would find (a process type
 * with the same ut_id, or the same ut_type for BOOT_TIME and the
 * others) and otherwise appends one; a reused line takes its slot
 * back, so the file stays small. It searches and writes under
 * flock(LOCK_EX), so two that append at once do not take the same
 * slot. */
#ifndef _UTMPX_H
#define _UTMPX_H
#include <sys/types.h>
#include <time.h>

#define _PATH_UTMPX "/var/run/utmpx"
#define UTMPX_FILE _PATH_UTMPX

#define UT_LINESIZE 32
#define UT_NAMESIZE 32
#define UT_HOSTSIZE 64

/* ut_type */
#define EMPTY         0
#define RUN_LVL       1
#define BOOT_TIME     2
#define NEW_TIME      3
#define OLD_TIME      4
#define INIT_PROCESS  5
#define LOGIN_PROCESS 6
#define USER_PROCESS  7
#define DEAD_PROCESS  8

struct utmpx {
    short ut_type;                  /* one of the above */
    pid_t ut_pid;                   /* the session's process (its shell) */
    char ut_line[UT_LINESIZE];      /* the terminal without "/dev/": console, pts/0 */
    char ut_id[4];                  /* the line's last four characters (not terminated) */
    char ut_user[UT_NAMESIZE];      /* the user's name */
    char ut_host[UT_HOSTSIZE];      /* where from: an address, or "" on the console */
    struct timeval ut_tv;           /* when the record was written */
};
#define ut_name ut_user             /* the old name, which BSD code uses */

void setutxent(void);               /* back to the first record */
struct utmpx *getutxent(void);      /* the next record, 0 at the end */
struct utmpx *getutxid(const struct utmpx *u);
struct utmpx *getutxline(const struct utmpx *u);
struct utmpx *pututxline(const struct utmpx *u);   /* root only; 0 on error */
void endutxent(void);               /* close the file */
#endif
