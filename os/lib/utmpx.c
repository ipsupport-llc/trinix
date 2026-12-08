/* utmpx.c - the login records in /var/run/utmpx (<utmpx.h>, docs/OS.md
 * "Login records"): an array of struct utmpx read and written whole,
 * through one descriptor kept open between calls (endutxent closes
 * it). */
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <utmpx.h>
#include <sys/file.h>

static int fd = -1;
static int fd_rw;                       /* opened for writing too */
static struct utmpx rec;                /* what getutx* return */

/* the file, for reading or for both; -1 if it cannot be opened */
static int utx_open(int rw)
{
    if (fd >= 0 && (fd_rw || !rw)) return 0;
    if (fd >= 0) close(fd);
    fd = open(_PATH_UTMPX, rw ? O_RDWR | O_CREAT : O_RDONLY, 0644);
    fd_rw = rw;
    return fd < 0 ? -1 : 0;
}

void setutxent(void)
{
    if (fd >= 0) lseek(fd, 0, SEEK_SET);
}

void endutxent(void)
{
    if (fd >= 0) close(fd);
    fd = -1;
}

struct utmpx *getutxent(void)
{
    if (utx_open(0) < 0) return 0;
    if (read(fd, &rec, sizeof rec) != sizeof rec) return 0;
    return &rec;
}

/* does r answer getutxid(u)? */
static int same_id(const struct utmpx *r, const struct utmpx *u)
{
    switch (u->ut_type) {
    case RUN_LVL: case BOOT_TIME: case NEW_TIME: case OLD_TIME:
        return r->ut_type == u->ut_type;
    case INIT_PROCESS: case LOGIN_PROCESS: case USER_PROCESS: case DEAD_PROCESS:
        return r->ut_type >= INIT_PROCESS && r->ut_type <= DEAD_PROCESS &&
               !strncmp(r->ut_id, u->ut_id, sizeof r->ut_id);
    }
    return 0;
}

struct utmpx *getutxid(const struct utmpx *u)
{
    struct utmpx *r;
    while ((r = getutxent()))
        if (same_id(r, u)) return r;
    return 0;
}

struct utmpx *getutxline(const struct utmpx *u)
{
    struct utmpx *r;
    while ((r = getutxent()))
        if ((r->ut_type == LOGIN_PROCESS || r->ut_type == USER_PROCESS) &&
            !strncmp(r->ut_line, u->ut_line, sizeof r->ut_line))
            return r;
    return 0;
}

/* write u over the record getutxid(u) finds from the start, or at the
 * end; the descriptor stays open for reading and writing. The search
 * and the write are one step under flock(LOCK_EX): two writers of new
 * records would otherwise both find the same end and the second would
 * write over the first */
struct utmpx *pututxline(const struct utmpx *u)
{
    struct utmpx w = *u;                /* u may be what getutxent returned */
    long at = -1, pos = 0;
    int ok;

    if (utx_open(1) < 0) return 0;
    flock(fd, LOCK_EX);
    lseek(fd, 0, SEEK_SET);
    while (read(fd, &rec, sizeof rec) == sizeof rec) {
        if (same_id(&rec, &w)) { at = pos; break; }
        pos += sizeof rec;
    }
    if (at < 0) at = lseek(fd, 0, SEEK_END) / (long)sizeof rec * (long)sizeof rec;
    ok = lseek(fd, at, SEEK_SET) >= 0 && write(fd, &w, sizeof w) == sizeof w;
    flock(fd, LOCK_UN);
    if (!ok) return 0;
    rec = w;
    return &rec;
}
