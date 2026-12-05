/* typroc.c - Tryton's subprocess.run (os/include/tryton.h,
 * docs/TRYTON-LIB.md) on fork, exec, pipes, poll and waitpid.
 *
 * The child's stdout and stderr are inherited, piped (captured) or
 * /dev/null; stderr may go to stdout. Its errors before exec (cwd,
 * exec itself) come back through a close-on-exec pipe and raise in the
 * parent, as CPython's FileNotFoundError does. Input and output move
 * together under poll, so a child that writes much while it reads
 * cannot block. A pipe carries trytes: text (text=True) is one code
 * point per tryte with universal newlines, bytes are one byte (0..255)
 * per tryte, as for files (tyfile.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <tryton.h>
#include <tytext.h>

typedef struct Acc { char *v; long n, cap; } Acc;

static void put(Acc *a, char *p, long n)
{
    if (a->n + n + 1 > a->cap) {
        long c = a->cap ? a->cap * 2 : 1024;
        while (c < a->n + n + 1) c *= 2;
        char *v = ty_gcleaf(c);
        if (a->n) memcpy(v, a->v, a->n);
        a->v = v;
        a->cap = c;
    }
    memcpy(a->v + a->n, p, n);
    a->n += n;
}

/* what a pipe gave, as str (text) or bytes */
static long result(Acc *a, long text)
{
    if (!text) {
        TyBytes *b = ty_bnew(a->n);
        for (long i = 0; i < a->n; i++) {
            if (a->v[i] < 0 || a->v[i] > 255)
                ty_fatal("ValueError", "subprocess: the output holds a tryte outside 0..255: use text=True");
            b->v[i] = (unsigned char)a->v[i];
        }
        return (long)b;
    }
    char *s = ty_gcleaf(a->n + 1);
    long k = 0;
    for (long i = 0; i < a->n; i++) {
        long c = a->v[i];
        if (c <= 0) ty_fatal("ValueError", "subprocess: the output holds a NUL or a negative tryte, which a str cannot hold");
        if (c == '\r') {
            if (i + 1 < a->n && a->v[i + 1] == '\n') i++;
            c = '\n';
        }
        s[k++] = (char)c;
    }
    s[k] = 0;
    return (long)ty_textcheck(s);
}

static void cloexec(int fd) { fcntl(fd, F_SETFD, FD_CLOEXEC); }

/* the child: never returns */
static void child(char **argv, char *cwd, int *in, int *out, int *err, long flags, int rep)
{
    long om = flags % 4, em = flags / 4 % 4;
    int null = -1;
    if (om == 2 || em == 2) null = open("/dev/null", O_RDWR);
    if (in[0] >= 0) dup2(in[0], 0);
    if (om == 1) dup2(out[1], 1);
    else if (om == 2) dup2(null, 1);
    if (em == 1) dup2(err[1], 2);
    else if (em == 2) dup2(null, 2);
    else if (em == 3) dup2(1, 2);
    int fds[7];
    fds[0] = in[0]; fds[1] = in[1]; fds[2] = out[0]; fds[3] = out[1]; fds[4] = err[0]; fds[5] = err[1]; fds[6] = null;
    for (int i = 0; i < 7; i++) if (fds[i] > 2) close(fds[i]);
    char e[2];
    e[0] = 0;
    if (cwd && chdir(cwd) < 0) e[0] = 1;
    else execvp(argv[0], argv);
    e[1] = (char)errno;
    write(rep, e, 2);
    _exit(255);
}

static char *signame(long sig)
{
    static char *names[] = { 0, "SIGHUP", "SIGINT", "SIGQUIT", "SIGILL", "SIGTRAP", "SIGABRT", "SIGBUS", "SIGFPE",
        "SIGKILL", "SIGUSR1", "SIGSEGV", "SIGUSR2", "SIGPIPE", "SIGALRM", "SIGTERM" };
    return sig > 0 && sig < 16 ? names[sig] : 0;
}

/* CalledProcessError(returncode, cmd), with CPython's text */
TyExc *ty_procerror(long rc, TyList *args)
{
    char *cmd = ty_repr((long)args, "Ls");
    char *s;
    if (rc < 0 && signame(-rc))
        s = ty_scatn(7, "Command '", cmd, "' died with <Signals.", signame(-rc), ": ", ty_str(-rc, "i"), ">.");
    else if (rc < 0) s = ty_scatn(5, "Command '", cmd, "' died with unknown signal ", ty_str(-rc, "i"), ".");
    else s = ty_scatn(5, "Command ", cmd, " returned non-zero exit status ", ty_str(rc, "i"), ".");
    TyExc *e = ty_exnew("CalledProcessError", s, ty_scatn(3, ty_str(rc, "i"), ", ", cmd));
    e->code = rc;
    return e;
}

/* subprocess.run(args, ...): flags = stdout (0 inherit, 1 pipe, 2
 * devnull) + 4 * stderr (also 3: to stdout) + 16 * text + 32 * input
 * given + 64 * check */
TyProc *ty_run(TyList *args, long flags, char *cwd, long input)
{
    long text = flags / 16 % 2, hasin = flags / 32 % 2, check = flags / 64 % 2;
    long om = flags % 4, em = flags / 4 % 4;
    if (!args->len) ty_fail("IndexError", "list index out of range");
    char **argv = malloc((args->len + 1) * sizeof(char *));
    if (!argv) ty_fatal("MemoryError", "out of memory");
    for (long i = 0; i < args->len; i++) argv[i] = (char *)args->v[i];
    argv[args->len] = 0;
    int in[2], out[2], err[2], rep[2];
    in[0] = in[1] = out[0] = out[1] = err[0] = err[1] = -1;
    if ((hasin && pipe(in) < 0) || (om == 1 && pipe(out) < 0) || (em == 1 && pipe(err) < 0) || pipe(rep) < 0) {
        free(argv);
        ty_raise(ty_oserror(errno, 0));
    }
    cloexec(rep[1]);
    long pid = fork();
    if (pid == 0) { close(rep[0]); child(argv, cwd, in, out, err, flags, rep[1]); }
    int forkerr = errno;
    free(argv);
    close(rep[1]);
    if (in[0] >= 0) close(in[0]);
    if (out[1] >= 0) close(out[1]);
    if (err[1] >= 0) close(err[1]);
    if (pid < 0) ty_raise(ty_oserror(forkerr, 0));
    char e[2];
    long k = read(rep[0], e, 2);
    close(rep[0]);
    if (k == 2) {
        int st;
        if (in[1] >= 0) close(in[1]);
        if (out[0] >= 0) close(out[0]);
        if (err[0] >= 0) close(err[0]);
        waitpid(pid, &st, 0);
        ty_raise(ty_oserror(e[1], e[0] ? cwd : (char *)args->v[0]));
    }
    /* input out, output in, together */
    Acc ao, ae;
    memset(&ao, 0, sizeof ao);
    memset(&ae, 0, sizeof ae);
    char *ip = 0;
    long ilen = 0, ipos = 0;
    if (hasin) {
        if (text) { ip = (char *)input; ilen = strlen(ip); }
        else { TyBytes *b = (TyBytes *)input; ip = (char *)b->v; ilen = b->len; }
        if (!ilen) { close(in[1]); in[1] = -1; }
    }
    sighandler_t old = signal(SIGPIPE, SIG_IGN);
    char buf[729];
    while (in[1] >= 0 || out[0] >= 0 || err[0] >= 0) {
        struct pollfd p[3];
        int np = 0;
        if (in[1] >= 0) { p[np].fd = in[1]; p[np].events = POLLOUT; p[np++].revents = 0; }
        if (out[0] >= 0) { p[np].fd = out[0]; p[np].events = POLLIN; p[np++].revents = 0; }
        if (err[0] >= 0) { p[np].fd = err[0]; p[np].events = POLLIN; p[np++].revents = 0; }
        if (poll(p, np, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        for (int i = 0; i < np; i++) {
            if (!p[i].revents) continue;
            if (p[i].fd == in[1]) {
                long n = ilen - ipos > 729 ? 729 : ilen - ipos;
                long w = write(in[1], ip + ipos, n);
                if (w > 0) ipos += w;
                if (w <= 0 || ipos >= ilen) { close(in[1]); in[1] = -1; }   /* done, or the child left (EPIPE) */
                continue;
            }
            long r = read(p[i].fd, buf, sizeof buf);
            if (r > 0) put(p[i].fd == out[0] ? &ao : &ae, buf, r);
            else if (p[i].fd == out[0]) { close(out[0]); out[0] = -1; }
            else { close(err[0]); err[0] = -1; }
        }
    }
    signal(SIGPIPE, old);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) ;
    ty_check_interrupt();
    TyProc *r = ty_gcalloc(sizeof(TyProc));
    r->args = args;
    r->rc = WIFSIGNALED(st) ? -WTERMSIG(st) : WEXITSTATUS(st);
    if (om == 1) r->out = result(&ao, text);
    if (em == 1) r->err = result(&ae, text);
    if (check && r->rc) ty_raise(ty_procerror(r->rc, args));
    return r;
}

long ty_proccheck(TyProc *r)
{
    if (r->rc) ty_raise(ty_procerror(r->rc, r->args));
    return 0;
}
