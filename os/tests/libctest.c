/* libctest - cases of the posix suite (tests/posix/run.sh) for what a
 * review of libc and the programs found wrong:
 *
 *   libctest strtol | semtmp | nocmd | spawnrace | utmpx | who | excl | fpos | bsd | cow | kq | all
 *
 * strtol: strtol and strtoll report a number out of range (ERANGE and
 * the limit), and leave *end at the start when there are no digits.
 * semtmp: sem_open's new file is written where nobody can plant a file
 * or a symbolic link, and its temporary name is no other semaphore's.
 * nocmd: wordexp's WRDE_NOCMD sees a $( after a ' inside ${ }, as sh does.
 * spawnrace: posix_spawn in two threads at once: a program the one
 * starts keeps no write end of the other's error pipe (the other's
 * call would wait until that program ends). utmpx: processes adding
 * login records at once lose none. who: a record file's control
 * characters are printed as ?, and a line that is a path is not
 * looked at. excl: open's O_CREAT|O_EXCL refuses any name that exists,
 * a symbolic link to nothing included (and makes nothing at its
 * target), O_NOFOLLOW refuses a link at the last component, and
 * O_CREAT with a mode of 0 makes a file with no permission bits;
 * mkstemp makes new 0600 files under different names, never through a
 * link, and wants six X's. fpos: save and restore buffered positions,
 * clear EOF and pushback on restore, and reject a nonseekable stream.
 *
 * Each case prints "<case> ok" when it holds, or "<case> FAILED: why". */
#include <sys/wait.h>
#include <sys/event.h>
#include <time.h>
#include <sys/stat.h>
#include <spawn.h>
#include <wordexp.h>
#include <semaphore.h>
#include <pthread.h>
#include <utmpx.h>
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <err.h>
#include <stdint.h>

static char *what = "?";

static void fail(char *why)
{
    printf("%s FAILED: %s (errno %d)\n", what, why, errno);
    exit(1);
}

#define CHECK(c, why) do { if (!(c)) fail(why); } while (0)

/* the file's text, up to n - 1 chars; "" when it cannot be read */
static char *slurp(char *path, char *buf, long n)
{
    int fd = open(path, O_RDONLY);
    long k = fd < 0 ? 0 : read(fd, buf, n - 1);
    if (fd >= 0) close(fd);
    buf[k > 0 ? k : 0] = 0;
    return buf;
}

static void put(char *path, char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, text, strlen(text)) != (long)strlen(text)) fail("write a file");
    close(fd);
}

/* ---- strtol ---- */
static void t_strtol(void)
{
    char buf[64], *s, *e;
    what = "strtol";
    snprintf(buf, sizeof buf, "%ld", LONG_MAX);
    errno = 0;
    CHECK(strtol(buf, &e, 10) == LONG_MAX && errno == 0 && !*e, "LONG_MAX itself");
    strcat(buf, "7");
    errno = 0;
    CHECK(strtol(buf, &e, 10) == LONG_MAX && errno == ERANGE && !*e, "above LONG_MAX: ERANGE, LONG_MAX, all digits taken");
    snprintf(buf, sizeof buf, "%ld", LONG_MIN);
    errno = 0;
    CHECK(strtol(buf, 0, 10) == LONG_MIN && errno == 0, "LONG_MIN itself");
    strcat(buf, "0");
    errno = 0;
    CHECK(strtol(buf, 0, 10) == LONG_MIN && errno == ERANGE, "below LONG_MIN: ERANGE, LONG_MIN");
    errno = 0;
    CHECK(strtol("99999999999999999999999999", 0, 16) == LONG_MAX && errno == ERANGE, "hex overflow");
    snprintf(buf, sizeof buf, "%lld", LLONG_MAX);
    errno = 0;
    CHECK(strtoll(buf, 0, 10) == LLONG_MAX && errno == 0, "LLONG_MAX itself");
    errno = 0;
    CHECK(strtoll("18446744073709551617", 0, 10) == LLONG_MAX && errno == ERANGE, "2^64+1: ERANGE, not 1");
    snprintf(buf, sizeof buf, "%lld", LLONG_MIN);
    errno = 0;
    CHECK(strtoll(buf, 0, 10) == LLONG_MIN && errno == 0, "LLONG_MIN itself");
    errno = 0;
    CHECK(strtoll("-99999999999999999999", 0, 10) == LLONG_MIN && errno == ERANGE, "below LLONG_MIN");
    s = "  -x";
    CHECK(strtol(s, &e, 10) == 0 && e == s, "no digits: *end at the start");
    s = "0x";
    CHECK(strtol(s, &e, 16) == 0 && e == s + 1, "0x without a hex digit: the 0");
    s = " \t\v-0x1F!";
    CHECK(strtol(s, &e, 0) == -31 && *e == '!', "blanks, sign, 0x");
    CHECK(strtoul("-1", 0, 10) == (unsigned long)-1, "strtoul of -1");
    printf("strtol ok\n");
}

/* ---- sem_open's new file ---- */
static int sem_dirs(void)                /* /tmp/.sem* left behind */
{
    DIR *d = opendir("/tmp");
    struct dirent *de;
    int n = 0;
    if (!d) return -1;
    while ((de = readdir(d))) if (!strncmp(de->d_name, ".sem", 4)) n++;
    closedir(d);
    return n;
}

static void t_semtmp(void)
{
    char name[32], name2[32], path[64], buf[64];
    int pid = getpid(), v = -1;
    sem_t *s, *s2;
    what = "semtmp";
    /* a planted symbolic link and a planted file where the old code
     * wrote its temporary file (/tmp/sem.NAME.PID) */
    put("/tmp/semtmp.victim", "keep me\n");
    snprintf(name, sizeof name, "/st%d", pid);
    snprintf(path, sizeof path, "/tmp/sem.st%d.%d", pid, pid);
    unlink(path);
    CHECK(symlink("/tmp/semtmp.victim", path) == 0, "symlink");
    s = sem_open(name, O_CREAT, 0600, 3);
    CHECK(s != SEM_FAILED, "sem_open beside a planted link");
    CHECK(sem_getvalue(s, &v) == 0 && v == 3, "its value");
    CHECK(!strcmp(slurp("/tmp/semtmp.victim", buf, sizeof buf), "keep me\n"), "the link's target was written");
    sem_close(s);
    sem_unlink(name);
    unlink(path);
    /* /a.PID's file was the temporary name of /a */
    snprintf(name2, sizeof name2, "/sa%d.%d", pid, pid);
    snprintf(name, sizeof name, "/sa%d", pid);
    s2 = sem_open(name2, O_CREAT | O_EXCL, 0600, 5);
    CHECK(s2 != SEM_FAILED, "sem_open /saPID.PID");
    s = sem_open(name, O_CREAT | O_EXCL, 0600, 0);
    CHECK(s != SEM_FAILED, "sem_open /saPID");
    CHECK(sem_getvalue(s2, &v) == 0 && v == 5, "the other semaphore's count was reset");
    CHECK(sem_unlink(name) == 0, "sem_unlink /saPID");
    sem_close(s2);
    s2 = sem_open(name2, 0);
    CHECK(s2 != SEM_FAILED, "the other semaphore's name went with /saPID");
    CHECK(sem_getvalue(s2, &v) == 0 && v == 5, "the other semaphore's count");
    sem_close(s2);
    sem_close(s);
    sem_unlink(name2);
    CHECK(sem_dirs() == 0, "a /tmp/.sem directory left behind");
    unlink("/tmp/semtmp.victim");
    printf("semtmp ok\n");
}

/* ---- wordexp ---- */
static void t_nocmd(void)
{
    wordexp_t we;
    char *w = "${x:-'}$(echo ran > /tmp/wx.ran)${y:-'}";
    struct stat st;
    what = "nocmd";
    unlink("/tmp/wx.ran");
    CHECK(wordexp(w, &we, WRDE_NOCMD) == WRDE_CMDSUB, "a $( after ' in ${ } under WRDE_NOCMD");
    CHECK(stat("/tmp/wx.ran", &st) < 0, "the command ran");
    CHECK(wordexp("${x:-'$(echo a)'}", &we, WRDE_NOCMD) == WRDE_CMDSUB, "a $( between 's in ${ }");
    CHECK(wordexp("'${x}' \"${y:-'}\"", &we, WRDE_NOCMD) == 0, "quotes around ${ } as before");
    wordfree(&we);
    /* the shell does run it: the scan must see what sh sees */
    CHECK(wordexp(w, &we, 0) == 0, "the words without WRDE_NOCMD");
    CHECK(stat("/tmp/wx.ran", &st) == 0, "sh ends ${ } at the first }: the scan and sh disagree");
    wordfree(&we);
    unlink("/tmp/wx.ran");
    printf("nocmd ok\n");
}

/* ---- posix_spawn in two threads ---- */
#define SLEEPERS 20
#define QUICK 150
static int sleepers[SLEEPERS], quick_done, quick_err;

static void *spawn_sleepers(void *a)
{
    char *av[] = { "sleep", "600", 0 };
    (void)a;
    for (int i = 0; i < SLEEPERS; i++)
        if (posix_spawn(&sleepers[i], "/bin/sleep", 0, 0, av, 0) != 0) sleepers[i] = 0;
    return 0;
}

static void *spawn_quick(void *a)
{
    char *av[] = { "true", 0 };
    (void)a;
    for (int i = 0; i < QUICK; i++) {
        int pid, st;
        if (posix_spawn(&pid, "/bin/true", 0, 0, av, 0) != 0) { quick_err = 1; break; }
        waitpid(pid, &st, 0);
    }
    __casi(&quick_done, 0, 1);
    return 0;
}

static void t_spawnrace(void)
{
    pthread_t a, b;
    int waited = 0;
    what = "spawnrace";
    CHECK(pthread_create(&a, 0, spawn_sleepers, 0) == 0, "pthread_create");
    CHECK(pthread_create(&b, 0, spawn_quick, 0) == 0, "pthread_create");
    pthread_join(a, 0);
    /* the quick spawns end in seconds; one that waits on a sleeper
     * holding its pipe waits 600: give up long before */
    while (!__casi(&quick_done, 0, 0) && waited < 240) { sleep(1); waited++; }
    int hung = !__casi(&quick_done, 0, 0);
    for (int i = 0; i < SLEEPERS; i++) if (sleepers[i] > 0) kill(sleepers[i], SIGKILL);
    pthread_join(b, 0);
    for (int i = 0; i < SLEEPERS; i++) if (sleepers[i] > 0) waitpid(sleepers[i], 0, 0);
    CHECK(!hung, "a posix_spawn waited for another thread's program");
    CHECK(!quick_err, "posix_spawn of /bin/true");
    printf("spawnrace ok\n");
}

/* ---- pututxline from racing processes ---- */
#define WRITERS 6
#define RECORDS 10
static void t_utmpx(void)
{
    struct utmpx u, *r;
    int pids[WRITERS], n = 0;
    what = "utmpx";
    for (int k = 0; k < WRITERS; k++) {
        if ((pids[k] = fork()) == 0) {
            for (int i = 0; i < RECORDS; i++) {
                memset(&u, 0, sizeof u);
                u.ut_type = DEAD_PROCESS;
                u.ut_pid = getpid();
                u.ut_id[0] = 'Q';
                u.ut_id[1] = 'a' + k;
                u.ut_id[2] = 'a' + i;
                snprintf(u.ut_line, sizeof u.ut_line, "race%d.%d", k, i);
                if (!pututxline(&u)) _exit(1);
            }
            _exit(0);
        }
    }
    for (int k = 0; k < WRITERS; k++) {
        int st;
        CHECK(waitpid(pids[k], &st, 0) == pids[k] && WIFEXITED(st) && WEXITSTATUS(st) == 0, "a writer failed");
    }
    setutxent();
    while ((r = getutxent()))
        if (r->ut_type == DEAD_PROCESS && r->ut_id[0] == 'Q' && !strncmp(r->ut_line, "race", 4)) n++;
    endutxent();
    if (n != WRITERS * RECORDS) { printf("utmpx: %d records of %d\n", n, WRITERS * RECORDS); fail("records lost"); }
    printf("utmpx ok\n");
}

/* ---- who over a record file anyone could write ---- */
static void record(int fd, char *user, char *line)
{
    struct utmpx u;
    memset(&u, 0, sizeof u);
    u.ut_type = USER_PROCESS;
    u.ut_pid = 1;
    strncpy(u.ut_user, user, sizeof u.ut_user);
    strncpy(u.ut_line, line, sizeof u.ut_line);
    if (write(fd, &u, sizeof u) != (long)sizeof u) fail("write a record");
}

static void t_who(void)
{
    char out[2048], *l2;
    int fd;
    what = "who";
    fd = open("/tmp/who.utx", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(fd >= 0, "open /tmp/who.utx");
    record(fd, "ab\033[2Jcd", "../etc/passwd");
    record(fd, "plain", "console");
    close(fd);
    CHECK(system("who -T /tmp/who.utx > /tmp/who.out") == 0, "who -T");
    slurp("/tmp/who.out", out, sizeof out);
    CHECK(!strchr(out, 27), "an escape reached the terminal");
    CHECK(!strncmp(out, "ab?[2Jcd ? ../etc/passwd", 24), "the first line: the name with ?, state ?");
    CHECK((l2 = strchr(out, '\n')) && !strncmp(l2 + 1, "plain    ", 9) && (l2[10] == '+' || l2[10] == '-'),
          "the console's state");
    unlink("/tmp/who.utx");
    unlink("/tmp/who.out");
    printf("who ok\n");
}

/* ---- excl ---- */
static void t_excl(void)
{
    char tpl[32], names[8][32];
    struct stat st;
    what = "excl";
    unlink("/tmp/ex.f"); unlink("/tmp/ex.l"); unlink("/tmp/ex.t"); unlink("/tmp/ex.d");
    put("/tmp/ex.f", "old\n");
    CHECK(open("/tmp/ex.f", O_RDWR | O_CREAT | O_EXCL, 0600) < 0 && errno == EEXIST, "O_EXCL on a file");
    CHECK(symlink("/tmp/ex.t", "/tmp/ex.l") == 0, "symlink");
    CHECK(open("/tmp/ex.l", O_RDWR | O_CREAT | O_EXCL, 0600) < 0 && errno == EEXIST, "O_EXCL on a dangling link");
    CHECK(stat("/tmp/ex.t", &st) < 0, "O_EXCL made the link's target");
    CHECK(symlink("/tmp/ex.f", "/tmp/ex.d") == 0, "symlink 2");
    CHECK(open("/tmp/ex.d", O_RDONLY | O_NOFOLLOW) < 0 && errno == ELOOP, "O_NOFOLLOW on a link");
    int fd = open("/tmp/ex.f", O_RDONLY | O_NOFOLLOW);
    CHECK(fd >= 0, "O_NOFOLLOW on a file");
    close(fd);
    fd = open("/tmp/ex.n", O_RDWR | O_CREAT | O_EXCL, 0600);
    CHECK(fd >= 0, "O_EXCL on a new name");
    close(fd);
    unlink("/tmp/ex.n");
    /* exit() flushes a stream that was never closed */
    long kid = fork();
    if (kid == 0) {
        FILE *lf = fopen("/tmp/ex.left", "w");
        if (lf) fputs("left open\n", lf);
        exit(0);
    }
    int kst = 0;
    waitpid(kid, &kst, 0);
    char got[32] = "";
    FILE *rf = fopen("/tmp/ex.left", "r");
    if (rf) { if (!fgets(got, sizeof got, rf)) got[0] = 0; fclose(rf); }
    CHECK(!strcmp(got, "left open\n"), "exit() flushes every open stream");
    unlink("/tmp/ex.left");
    fd = open("/tmp/ex.z", O_RDWR | O_CREAT | O_EXCL, 0);     /* a mode of 0 is 0, as POSIX says */
    CHECK(fd >= 0 && fstat(fd, &st) == 0 && (st.st_mode & 0777) == 0, "O_CREAT with mode 0");
    close(fd);
    unlink("/tmp/ex.z");
    for (int k = 0; k < 8; k++) {
        strcpy(tpl, "/tmp/mkst.XXXXXX");
        fd = mkstemp(tpl);
        CHECK(fd >= 0, "mkstemp");
        CHECK(fstat(fd, &st) == 0 && (st.st_mode & 0777) == 0600 && st.st_size == 0, "mkstemp's mode");
        close(fd);
        for (int j = 0; j < k; j++) CHECK(strcmp(names[j], tpl) != 0, "mkstemp gave a name twice");
        strcpy(names[k], tpl);
    }
    for (int k = 0; k < 8; k++) unlink(names[k]);
    strcpy(tpl, "/tmp/mkst.XXXXX");
    CHECK(mkstemp(tpl) < 0 && errno == EINVAL, "mkstemp with five X's");
    unlink("/tmp/ex.f"); unlink("/tmp/ex.l"); unlink("/tmp/ex.d");
    printf("excl ok\n");
}

static void t_fpos(void)
{
    fpos_t start, middle, saved;
    int p[2];
    what = "fpos";
    FILE *f = tmpfile();
    CHECK(f && fgetpos(f, &start) == 0, "position in an empty file");
    CHECK(fputs("abc", f) >= 0, "buffered write");
    CHECK(fsetpos(f, &start) == 0 && fgetc(f) == 'a', "restore after writing");
    CHECK(fgetpos(f, &middle) == 0, "save with unread buffered data");
    CHECK(fgetc(f) == 'b' && fgetc(f) == 'c' && fgetc(f) == EOF && feof(f), "read through EOF");
    CHECK(fsetpos(f, &middle) == 0 && !feof(f) && fgetc(f) == 'b', "restore clears EOF");
    CHECK(ungetc('x', f) == 'x' && fgetpos(f, &saved) == 0, "save after pushback");
    CHECK(fsetpos(f, &saved) == 0 && fgetc(f) == 'b', "restore discards pushback");
    CHECK(fclose(f) == 0, "close temporary file");

    CHECK(pipe(p) == 0 && write(p[1], "ab", 2) == 2, "write to a pipe");
    close(p[1]);
    f = fdopen(p[0], "r");
    CHECK(f && fgetc(f) == 'a', "read ahead on the pipe");
    saved = start;
    CHECK(fgetpos(f, &saved) != 0 && errno == ESPIPE && saved == start, "cannot save pipe position");
    CHECK(fsetpos(f, &start) != 0 && errno == ESPIPE, "cannot restore pipe position");
    CHECK(fgetc(f) == 'b' && fclose(f) == 0, "failed seek preserves buffered input");
    printf("fpos ok\n");
}

/* ---- the BSD library functions of os/lib/bsd.c ---- */
static void t_bsd(void)
{
    char buf[16], *rest, *a, *b, *c, *e;
    const char *es = (const char *)1;
    void *q;
    long pid;
    int st;

    what = "bsd";
    memset(buf, 'x', sizeof buf);
    CHECK(strlcpy(buf, "abcdef", 4) == 6 && !strcmp(buf, "abc"), "strlcpy truncates and counts the whole string");
    strcpy(buf, "ab");
    CHECK(strlcat(buf, "cdef", sizeof buf) == 6 && !strcmp(buf, "abcdef"), "strlcat appends and counts the whole string");
    rest = (char *)"a::b";
    strcpy(buf, rest);
    rest = buf;
    a = strsep(&rest, ":");
    b = strsep(&rest, ":");
    c = strsep(&rest, ":");
    CHECK(a && b && c && !strcmp(a, "a") && !*b && !strcmp(c, "b") && rest == 0, "strsep's empty field and end");
    errno = 0;
    q = reallocarray(0, SIZE_MAX / 2 + 1, 2);
    CHECK(q == 0 && errno == ENOMEM, "reallocarray overflow");
    q = reallocarray(0, 2, 3);
    CHECK(q != 0, "reallocarray allocates");
    free(q);
    errno = 0;
    CHECK(strtonum("42", 0, 100, &es) == 42 && es == 0, "strtonum in range");
    CHECK(strtonum("x", 0, 100, &es) == 0 && es && !strcmp(es, "invalid"), "strtonum invalid");
    CHECK(strtonum("-1", 0, 100, &es) == 0 && es && !strcmp(es, "too small"), "strtonum too small");
    CHECK(strtonum("101", 0, 100, &es) == 0 && es && !strcmp(es, "too large"), "strtonum too large");
    CHECK(strtol("12x", &e, 10) == 12 && e && *e == 'x', "strtol still works beside strtonum");
    {
        const char h[] = "aa\0bcaa\0bc";
        CHECK(memmem(h, sizeof h, "a\0b", 3) == h + 1, "memmem finds bytes past NUL");
        CHECK(memmem(h, sizeof h, "c\0a", 3) == 0, "memmem reports no match");
        CHECK(memmem(h, sizeof h, "", 0) == h, "an empty needle matches at the start");
    }
    {
        char path[] = "/tmp/libctest-errXXXXXX";
        char msg[64];
        long nr;
        int fd = mkstemp(path);
        CHECK(fd >= 0, "mkstemp for errx");
        unlink(path);
        pid = fork();
        CHECK(pid >= 0, "fork for errx");
        if (pid == 0) {
            dup2(fd, 2);
            errx(7, "hidden");
            _exit(8);
        }
        CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 7, "errx exits with its status");
        lseek(fd, 0, SEEK_SET);
        nr = read(fd, msg, sizeof msg - 1);
        if (nr < 0) nr = 0;
        msg[nr] = 0;
        close(fd);
        CHECK(!strcmp(msg, "libctest: hidden\n"), "errx prints the program's basename and message");
    }
    printf("bsd ok\n");
}

/* ---- copy-on-write fork (mem.c): each side writes its own copy ---- */
static char cow_buf[3 * 4096];          /* data pages fork shares */
static void t_cow(void)
{
    int fd[2];
    memset(cow_buf, 'p', sizeof cow_buf);
    CHECK(pipe(fd) == 0, "a pipe");
    pid_t pid = fork();
    if (pid == 0) {
        /* the child: its writes, and the kernel's read() into a shared page */
        cow_buf[0] = 'c';
        int ok = cow_buf[0] == 'c' && cow_buf[4096] == 'p';
        ok = ok && read(fd[0], cow_buf + 4096, 3) == 3 && !memcmp(cow_buf + 4096, "kid", 3);
        _exit(ok ? 0 : 1);
    }
    CHECK(write(fd[1], "kid", 3) == 3, "the pipe takes the child's bytes");
    int st;
    CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0,
          "the child sees its own writes and read()'s");
    CHECK(cow_buf[0] == 'p' && cow_buf[4096] == 'p', "the parent's pages are untouched by them");
    cow_buf[4096] = 'q';                /* the last holder: written in place */
    CHECK(cow_buf[4096] == 'q' && cow_buf[8191] == 'p', "the parent writes after the child is gone");
    /* many children at once, each writing the shared page */
    pid_t kids[40];
    int n = 0;
    for (; n < 40; n++) {
        kids[n] = fork();
        if (kids[n] == 0) { memset(cow_buf, 'a' + n % 26, 4096); _exit(cow_buf[100] == 'a' + n % 26 ? 0 : 1); }
        if (kids[n] < 0) break;
    }
    int good = 1;
    for (int i = 0; i < n; i++) good &= waitpid(kids[i], &st, 0) == kids[i] && WIFEXITED(st) && !WEXITSTATUS(st);
    CHECK(n == 40 && good && cow_buf[100] == 'p', "40 children write their copies, the parent keeps its own");
    close(fd[0]);
    close(fd[1]);
    printf("cow ok\n");
}

/* ---- kqueue(2) and kevent(2) (kqueue.c) ---- */
static int kq_wait(int kq, struct kevent *ev, int n, long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = ms % 1000 * 1000000;
    return kevent(kq, 0, 0, ev, n, ms < 0 ? 0 : &ts);
}

static void t_kq(void)
{
    int kq = kqueue(), p[2], q[2];
    struct kevent ch[2], ev[8];
    CHECK(kq >= 0 && pipe(p) == 0 && pipe(q) == 0, "kqueue and two pipes");
    EV_SET(&ch[0], p[0], EVFILT_READ, EV_ADD, 0, 0, (void *)11);
    EV_SET(&ch[1], p[1], EVFILT_WRITE, EV_ADD, 0, 0, (void *)22);
    CHECK(kevent(kq, ch, 2, 0, 0, 0) == 0, "two notes added");
    int n = kq_wait(kq, ev, 8, 0);
    CHECK(n == 1 && ev[0].filter == EVFILT_WRITE && (int)ev[0].ident == p[1] && ev[0].udata == (void *)22,
          "an empty pipe: only the write end is ready, with its udata");
    CHECK(write(p[1], "x", 1) == 1, "a byte into the pipe");
    n = kq_wait(kq, ev, 8, 0);
    CHECK(n == 2, "then both ends are");
    EV_SET(&ch[0], p[1], EVFILT_WRITE, EV_DELETE, 0, 0, 0);
    CHECK(kevent(kq, ch, 1, 0, 0, 0) == 0 && kq_wait(kq, ev, 8, 0) == 1 && ev[0].filter == EVFILT_READ,
          "the write note deleted: only the read one");
    char c;
    CHECK(read(p[0], &c, 1) == 1 && kq_wait(kq, ev, 8, 0) == 0, "read empty again: nothing ready");
    /* EV_CLEAR: reported when it becomes ready, not while it stays so */
    EV_SET(&ch[0], p[0], EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, 0);
    kevent(kq, ch, 1, 0, 0, 0);
    write(p[1], "y", 1);
    CHECK(kq_wait(kq, ev, 8, 0) == 1 && kq_wait(kq, ev, 8, 0) == 0, "EV_CLEAR: once, then quiet while unread");
    read(p[0], &c, 1);
    write(p[1], "z", 1);
    CHECK(kq_wait(kq, ev, 8, 0) == 1, "EV_CLEAR: again after it drained and filled");
    read(p[0], &c, 1);
    /* EV_ONESHOT: once, then gone */
    EV_SET(&ch[0], q[1], EVFILT_WRITE, EV_ADD | EV_ONESHOT, 0, 0, 0);
    kevent(kq, ch, 1, 0, 0, 0);
    n = kq_wait(kq, ev, 8, 0);
    EV_SET(&ch[0], q[1], EVFILT_WRITE, EV_DELETE, 0, 0, 0);
    CHECK(n == 1 && kevent(kq, ch, 1, 0, 0, 0) < 0 && errno == ENOENT, "EV_ONESHOT: reported once and removed");
    /* an error in the change list comes back as an event */
    EV_SET(&ch[0], 999, EVFILT_READ, EV_ADD, 0, 0, 0);
    n = kevent(kq, ch, 1, ev, 8, 0);
    CHECK(n == 1 && (ev[0].flags & EV_ERROR) && ev[0].data == EBADF, "a bad descriptor: EV_ERROR with EBADF");
    /* a timeout with nothing ready */
    long t0 = clock() * 1000 / CLOCKS_PER_SEC;
    struct timespec t1, t2;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    n = kq_wait(kq, ev, 8, 150);
    clock_gettime(CLOCK_MONOTONIC, &t2);
    long el = (t2.tv_sec - t1.tv_sec) * 1000 + (t2.tv_nsec - t1.tv_nsec) / 1000000;
    (void)t0;
    CHECK(n == 0 && el >= 140, "a 150 ms timeout with nothing ready");
    /* woken by another process's write while it sleeps */
    pid_t pid = fork();
    if (pid == 0) { usleep(200000); write(p[1], "w", 1); _exit(0); }
    n = kq_wait(kq, ev, 8, -1);
    CHECK(n == 1 && ev[0].filter == EVFILT_READ, "a sleeping kevent woken by a write");
    waitpid(pid, 0, 0);
    read(p[0], &c, 1);
    /* the writer closed: EV_EOF; the reader closed: the note goes */
    close(p[1]);
    n = kq_wait(kq, ev, 8, 0);
    CHECK(n == 1 && (ev[0].flags & EV_EOF), "the write end closed: EV_EOF");
    close(p[0]);
    CHECK(pipe(p) == 0 && write(p[1], "x", 1) == 1, "reuse the closed descriptors");
    CHECK(kq_wait(kq, ev, 8, 0) == 0, "a closed descriptor's note is gone even after reuse");
    close(p[0]);
    close(p[1]);
    /* 100 pipes, one ready: that one */
    int fds[100][2], ok = 1;
    for (int i = 0; i < 100 && ok; i++) {
        ok = pipe(fds[i]) == 0;
        EV_SET(&ch[0], fds[i][0], EVFILT_READ, EV_ADD, 0, 0, (void *)(long)i);
        ok = ok && kevent(kq, ch, 1, 0, 0, 0) == 0;
    }
    write(fds[73][1], "!", 1);
    n = kq_wait(kq, ev, 8, 0);
    CHECK(ok && n == 1 && ev[0].udata == (void *)73L, "100 pipes, the one ready of them");
    for (int i = 0; i < 100; i++) { close(fds[i][0]); close(fds[i][1]); }
    close(q[0]);
    close(q[1]);
    close(kq);
    printf("kq ok\n");
}

int main(int argc, char **argv)
{
    char *c = argc > 1 ? argv[1] : "all";
    int all = !strcmp(c, "all");
    if (all || !strcmp(c, "strtol")) t_strtol();
    if (all || !strcmp(c, "semtmp")) t_semtmp();
    if (all || !strcmp(c, "nocmd")) t_nocmd();
    if (all || !strcmp(c, "spawnrace")) t_spawnrace();
    if (all || !strcmp(c, "utmpx")) t_utmpx();
    if (all || !strcmp(c, "who")) t_who();
    if (all || !strcmp(c, "excl")) t_excl();
    if (all || !strcmp(c, "fpos")) t_fpos();
    if (all || !strcmp(c, "bsd")) t_bsd();
    if (all || !strcmp(c, "cow")) t_cow();
    if (all || !strcmp(c, "kq")) t_kq();
    return 0;
}
