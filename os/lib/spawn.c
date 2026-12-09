/* spawn.c - <spawn.h>: posix_spawn over fork and execve. The child
 * reports an error before or at exec through a pipe that exec closes
 * (FD_CLOEXEC): the parent reads 0 bytes when the program runs, or the
 * errno, and then reaps the child. The pipe is made and marked
 * FD_CLOEXEC under a lock that the fork is in too: a child another
 * thread's posix_spawn forks never gets a write end that is not
 * marked yet and keeps it past its exec (the parent's read would wait
 * for that program to end). A thread's plain fork can still fall
 * between pipe and fcntl; there is no pipe2. */
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/wait.h>
#include <pthread.h>

#define A_OPEN  1
#define A_CLOSE 2
#define A_DUP2  3

struct __spawn_action { int op, fd, newfd, oflag; mode_t mode; char *path; };

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa)
{
    fa->n = fa->cap = 0;
    fa->a = 0;
    return 0;
}

int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa)
{
    for (int i = 0; i < fa->n; i++) free(fa->a[i].path);
    free(fa->a);
    fa->n = fa->cap = 0;
    fa->a = 0;
    return 0;
}

static int add(posix_spawn_file_actions_t *fa, int op, int fd, int newfd, const char *path, int oflag, mode_t mode)
{
    if (fd < 0 || newfd < 0) return EBADF;
    if (fa->n == fa->cap) {
        int cap = fa->cap ? fa->cap * 2 : 4;
        struct __spawn_action *a = realloc(fa->a, cap * sizeof *a);
        if (!a) return ENOMEM;
        fa->a = a;
        fa->cap = cap;
    }
    struct __spawn_action *x = &fa->a[fa->n];
    x->op = op;
    x->fd = fd;
    x->newfd = newfd;
    x->oflag = oflag;
    x->mode = mode;
    x->path = 0;
    if (path && !(x->path = strdup((char *)path))) return ENOMEM;
    fa->n++;
    return 0;
}

int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *fa, int fd, const char *path, int oflag, mode_t mode)
{
    return add(fa, A_OPEN, fd, 0, path, oflag, mode);
}

int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *fa, int fd) { return add(fa, A_CLOSE, fd, 0, 0, 0, 0); }

int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa, int fd, int newfd)
{
    return add(fa, A_DUP2, fd, newfd, 0, 0, 0);
}

int posix_spawnattr_init(posix_spawnattr_t *a)
{
    memset(a, 0, sizeof *a);
    return 0;
}

int posix_spawnattr_destroy(posix_spawnattr_t *a) { (void)a; return 0; }
int posix_spawnattr_getflags(const posix_spawnattr_t *a, short *f) { *f = a->flags; return 0; }
int posix_spawnattr_getpgroup(const posix_spawnattr_t *a, pid_t *g) { *g = a->pgroup; return 0; }
int posix_spawnattr_setpgroup(posix_spawnattr_t *a, pid_t g) { a->pgroup = g; return 0; }
int posix_spawnattr_getsigmask(const posix_spawnattr_t *a, sigset_t *m) { *m = a->mask; return 0; }
int posix_spawnattr_setsigmask(posix_spawnattr_t *a, const sigset_t *m) { a->mask = *m; return 0; }
int posix_spawnattr_getsigdefault(const posix_spawnattr_t *a, sigset_t *d) { *d = a->def; return 0; }
int posix_spawnattr_setsigdefault(posix_spawnattr_t *a, const sigset_t *d) { a->def = *d; return 0; }

int posix_spawnattr_setflags(posix_spawnattr_t *a, short f)
{
    if (f < 0 || f > 63) return EINVAL;
    a->flags = f;
    return 0;
}

/* exec file: through PATH when search is set and it has no '/'. The
 * errno to report when nothing ran */
static int run(const char *file, char *const argv[], char *const envp[], int search)
{
    char path[256];
    if (!search || strchr((char *)file, '/')) {
        execve((char *)file, (char **)argv, (char **)envp);
        return errno;
    }
    char *p = getenv("PATH");
    int err = ENOENT;
    if (!p || !*p) p = "/bin:/usr/bin";
    while (*p) {
        int n = 0;
        while (p[n] && p[n] != ':') n++;
        snprintf(path, sizeof path, "%.*s/%s", n, p, file);
        execve(path, (char **)argv, (char **)envp);
        if (errno == EACCES) err = EACCES;            /* found, but not runnable: say so */
        else if (errno != ENOENT && errno != ENOTDIR) return errno;
        p += n;
        if (*p == ':') p++;
    }
    return err;
}

/* the error pipe ep is in the way of action a: move it */
static int in_way(struct __spawn_action *a, int ep) { return a->fd == ep || (a->op == A_DUP2 && a->newfd == ep); }

/* the child's side: the errno that stopped it */
static int child(int *ep, const char *file, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                 char *const argv[], char *const envp[], int search)
{
    if (at) {
        if (at->flags & POSIX_SPAWN_SETSIGDEF)
            for (int s = 1; s < NSIG; s++)
                if (s != SIGKILL && s != SIGSTOP && sigismember((sigset_t *)&at->def, s) == 1) signal(s, SIG_DFL);
        if ((at->flags & POSIX_SPAWN_SETSIGMASK) && sigprocmask(SIG_SETMASK, (sigset_t *)&at->mask, 0) < 0) return errno;
        if ((at->flags & POSIX_SPAWN_SETPGROUP) && setpgid(0, at->pgroup) < 0) return errno;
        if ((at->flags & POSIX_SPAWN_RESETIDS) && (setegid(getgid()) < 0 || seteuid(getuid()) < 0)) return errno;
    }
    for (int i = 0; fa && i < fa->n; i++) {
        struct __spawn_action *a = &fa->a[i];
        while (in_way(a, *ep)) {
            int n = fcntl(*ep, F_DUPFD, *ep + 1);
            if (n < 0) return errno;
            fcntl(n, F_SETFD, FD_CLOEXEC);
            close(*ep);
            *ep = n;
        }
        if (a->op == A_CLOSE) close(a->fd);       /* closing a closed one is not an error */
        else if (a->op == A_DUP2) {
            if (a->fd == a->newfd) {
                if (fcntl(a->fd, F_SETFD, 0) < 0) return errno;   /* POSIX: it stays open, without FD_CLOEXEC */
            } else if (dup2(a->fd, a->newfd) < 0) return errno;
        } else {
            int fd = open(a->path, a->oflag, a->mode);
            if (fd < 0) return errno;
            if (fd != a->fd) {
                if (dup2(fd, a->fd) < 0) return errno;
                close(fd);
            }
        }
    }
    return run(file, argv, envp, search);
}

static int spawn(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *at,
                 char *const argv[], char *const envp[], int search)
{
    static int lock;
    int p[2], e = 0;
    __lockw(&lock);
    if (pipe(p) < 0) { e = errno; __unlockw(&lock); return e; }
    fcntl(p[0], F_SETFD, FD_CLOEXEC);
    fcntl(p[1], F_SETFD, FD_CLOEXEC);
    int c = fork();
    if (c != 0) __unlockw(&lock);           /* the child's copy is never used */
    if (c < 0) {
        e = errno;
        close(p[0]);
        close(p[1]);
        return e;
    }
    if (c == 0) {
        close(p[0]);
        e = child(&p[1], file, fa, at, argv, envp ? envp : environ, search);
        write(p[1], &e, sizeof e);
        _exit(127);
    }
    close(p[1]);
    long n = read(p[0], &e, sizeof e);
    close(p[0]);
    if (n == (long)sizeof e) {
        waitpid(c, 0, 0);
        return e;
    }
    if (pid) *pid = c;
    return 0;
}

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *attr,
                char *const argv[], char *const envp[])
{
    return spawn(pid, path, fa, attr, argv, envp, 0);
}

int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *attr,
                 char *const argv[], char *const envp[])
{
    return spawn(pid, file, fa, attr, argv, envp, 1);
}
