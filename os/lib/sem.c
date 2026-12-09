/* sem.c - <semaphore.h>: counting semaphores on a futex word, the count.
 *
 * sem_wait takes one when the count is above 0 (CAS), else it counts
 * itself in waiters and sleeps on the count while it is 0; sem_post
 * adds one and wakes a sleeper when there are waiters. A post between
 * a waiter's look and its sleep changes the count, so the futex call
 * returns at once (EAGAIN) and the waiter looks again.
 */
#include <semaphore.h>
#include <pthread.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>

static long get(int *p) { return __casi(p, 0, 0); }

static long add(int *p, long d)        /* atomic *p += d: the new value */
{
    for (;;) {
        long o = __casi(p, 0, 0);
        if (__casi(p, (int)o, (int)(o + d)) == o) return o + d;
    }
}

int sem_init(sem_t *s, int pshared, unsigned value)
{
    if (value > SEM_VALUE_MAX) { errno = EINVAL; return -1; }
    s->value = (int)value;
    s->waiters = 0;
    s->pshared = pshared != 0;
    return 0;
}

int sem_destroy(sem_t *s) { (void)s; return 0; }

int sem_trywait(sem_t *s)
{
    for (;;) {
        long v = get(&s->value);
        if (v <= 0) { errno = EAGAIN; return -1; }
        if (__casi(&s->value, (int)v, (int)(v - 1)) == v) return 0;
    }
}

static long ms_until(struct timespec *t)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (t->tv_sec - now.tv_sec) * 1000 + (t->tv_nsec - now.tv_nsec) / 1000000;
}

static int take(sem_t *s, struct timespec *abs)
{
    if (abs && (abs->tv_nsec < 0 || abs->tv_nsec >= 1000000000)) { errno = EINVAL; return -1; }
    for (;;) {
        if (sem_trywait(s) == 0) return 0;
        long ms = 0;
        if (abs && (ms = ms_until(abs)) <= 0) { errno = ETIMEDOUT; return -1; }
        add(&s->waiters, 1);
        long r = _futex(&s->value, FUTEX_WAIT | FUTEX_CANCEL, 0, ms);
        add(&s->waiters, -1);
        if (r == -ECANCELED) __pthread_cancelled();
        if (r == -EINTR) { errno = EINTR; return -1; }
    }
}

int sem_wait(sem_t *s) { return take(s, 0); }
int sem_timedwait(sem_t *s, struct timespec *abstime) { return take(s, abstime); }

int sem_post(sem_t *s)
{
    for (;;) {
        long v = get(&s->value);
        if (v >= SEM_VALUE_MAX) { errno = EOVERFLOW; return -1; }
        if (__casi(&s->value, (int)v, (int)(v + 1)) == v) break;
    }
    if (get(&s->waiters) > 0) _futex(&s->value, FUTEX_WAKE, 1, 0);
    return 0;
}

int sem_getvalue(sem_t *s, int *value)
{
    *value = (int)get(&s->value);
    return 0;
}

/* ---- named: /tmp/sem.NAME mapped shared ---- */

static int sem_path(const char *name, char *path, long n)
{
    if (!name || name[0] != '/' || !name[1] || strchr(name + 1, '/')) { errno = EINVAL; return -1; }
    if ((long)strlen(name + 1) + 4 > NAME_MAX || (long)strlen(name) + 9 >= n) { errno = ENAMETOOLONG; return -1; }   /* sem.NAME is a file name */
    snprintf(path, n, "/tmp/sem.%s", name + 1);
    return 0;
}

/* a name for the directory a new semaphore is made in: /tmp/.sem and
 * ten letters or digits from /dev/urandom (from the pid and the clock
 * when it cannot be read), so that no one can guess it. Its leading
 * dot keeps it apart from every semaphore's file, sem.NAME */
static void dirname_for(char *dir, long n, long seq)
{
    static char *digits = "abcdefghijklmnopqrstuvwxyz0123456789";
    unsigned char r[10];
    char s[11];
    long v = getpid() * 7919 + uptime() * 104729 + seq * 31;
    int fd = open("/dev/urandom", O_RDONLY), got = fd >= 0 ? (int)read(fd, r, sizeof r) : 0;
    if (fd >= 0) close(fd);
    for (int i = 0; i < 10; i++) {
        long x = i < got ? r[i] % 256 : 0;
        x = (x + v) % 36;
        v = v / 36 + x * 7;
        s[i] = digits[x];
    }
    s[10] = 0;
    snprintf(dir, n, "/tmp/.sem%s", s);
}

/* a new semaphore file: written whole, then linked to its name, so no
 * opener ever maps it half made. It is written in a directory of its
 * own, which mkdir makes or fails on whatever has the name (a planted
 * file or symbolic link too) and which only this user may enter: no
 * one else can put a file of theirs in its place or point it
 * elsewhere. 1 made, 0 the name exists, -1 an error */
static int create(char *path, int mode, unsigned value, int *fd)
{
    char dir[32], tmp[40];
    sem_t s0;
    int tries = 0;
    for (;;) {
        dirname_for(dir, sizeof dir, tries);
        if (mkdir(dir, 0700) == 0) break;
        if (errno != EEXIST || ++tries == 50) return -1;
    }
    chmod(dir, 0700);                       /* whatever the umask */
    snprintf(tmp, sizeof tmp, "%s/s", dir);
    sem_init(&s0, 1, value);
    int t = open(tmp, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, mode);
    if (t < 0 || write(t, &s0, sizeof s0) != (long)sizeof s0) {
        int e = errno;
        if (t >= 0) { close(t); unlink(tmp); }
        rmdir(dir);
        errno = e;
        return -1;
    }
    int r = link(tmp, path);
    int e = errno;
    unlink(tmp);
    rmdir(dir);
    if (r == 0) { *fd = t; return 1; }
    close(t);
    errno = e;
    return e == EEXIST ? 0 : -1;
}

sem_t *sem_open(const char *name, int oflag, ...)
{
    char path[NAME_MAX + 16];
    int fd = -1;
    if (sem_path(name, path, sizeof path) < 0) return SEM_FAILED;
    if (oflag & O_CREAT) {
        va_list ap;
        va_start(ap, oflag);
        int mode = va_arg(ap, int);
        unsigned value = va_arg(ap, unsigned);
        va_end(ap);
        if (value > SEM_VALUE_MAX) { errno = EINVAL; return SEM_FAILED; }
        int r = create(path, mode, value, &fd);
        if (r < 0) return SEM_FAILED;
        if (r == 0 && (oflag & O_EXCL)) { errno = EEXIST; return SEM_FAILED; }
    }
    if (fd < 0 && (fd = open(path, O_RDWR)) < 0) return SEM_FAILED;
    void *m = mmap(0, sizeof(sem_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    return m == MAP_FAILED ? SEM_FAILED : (sem_t *)m;
}

int sem_close(sem_t *s) { return munmap(s, sizeof(sem_t)); }

int sem_unlink(const char *name)
{
    char path[NAME_MAX + 16];
    if (sem_path(name, path, sizeof path) < 0) return -1;
    return unlink(path);
}
