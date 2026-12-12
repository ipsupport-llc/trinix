/* jobtest - job control in the kernel (docs/OS.md "Job control"), for
 * the jobs suite: stop and continue with kill, waitpid with WUNTRACED,
 * WCONTINUED and WNOHANG, SIGCHLD on a stop, a stopped sleeper, a caught
 * and an ignored SIGTSTP, SIGTSTP to an orphaned group, SIGKILL to a
 * stopped process, a stopped process with two threads, a stop not
 * collected before a continue, forks while the group stops, and on the
 * terminal (fds 0 and 1, where jobtest runs in the foreground) a
 * background group's write with TOSTOP, its tcsetattr and its read
 * (SIGTTOU, SIGTTOU, SIGTTIN). Each step prints
 * one line; waits are for events (a state in /proc, a pipe), not time. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <termios.h>
#include <sys/wait.h>

static volatile int nchld, ntstp;
static void on_chld(int s) { (void)s; nchld++; }
static void on_tstp(int s) { (void)s; ntstp++; }

/* the state letter of pid in /proc (R, S, T, Z), 0 when it is gone */
static int state(int pid)
{
    char name[64], buf[512];
    snprintf(name, sizeof name, "/proc/%d/status", pid);
    int fd = open(name, O_RDONLY);
    if (fd < 0) return 0;
    long n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    char *s = strstr(buf, "State:\t");
    return s ? s[7] : 0;
}

static void wait_state(int pid, int want)
{
    while (state(pid) != want) usleep(10000);
}

static void spin(void) { for (;;) ; }

static int spinner(void)
{
    int pid = fork();
    if (pid == 0) spin();
    return pid;
}

static void *thr(void *a) { (void)a; spin(); return 0; }

static void show(char *what, int r, int st)
{
    if (r <= 0) { printf("%s: waitpid %d errno %d\n", what, r, errno); return; }
    if (WIFSTOPPED(st)) printf("%s: stopped by %d\n", what, WSTOPSIG(st));
    else if (WIFCONTINUED(st)) printf("%s: continued\n", what);
    else if (WIFSIGNALED(st)) printf("%s: killed by %d\n", what, WTERMSIG(st));
    else printf("%s: exit %d\n", what, WEXITSTATUS(st));
}

int main(void)
{
    int st, r;
    setvbuf(stdout, 0, _IONBF, 0);
    signal(SIGCHLD, on_chld);

    /* stop, continue, kill; the child leads a group of its own */
    int c = spinner();
    setpgid(c, c);
    kill(c, SIGSTOP);
    r = waitpid(c, &st, WUNTRACED);
    show("sigstop", r, st);
    printf("state after stop: %c\n", state(c));
    printf("sigchld on stop: %d\n", nchld > 0);
    r = waitpid(c, &st, WUNTRACED | WNOHANG);
    printf("stop reported once: %d\n", r);
    kill(c, SIGCONT);
    r = waitpid(c, &st, WCONTINUED);
    show("sigcont", r, st);
    wait_state(c, 'R');
    printf("state after cont: R\n");
    kill(c, SIGTSTP);
    r = waitpid(-c, &st, WUNTRACED);         /* by its group */
    show("sigtstp", r, st);
    kill(c, SIGKILL);
    r = waitpid(c, &st, 0);
    show("sigkill while stopped", r, st);

    /* without WUNTRACED a stop is not reported */
    c = spinner();
    kill(c, SIGSTOP);
    wait_state(c, 'T');
    r = waitpid(c, &st, WNOHANG);
    printf("stop without WUNTRACED: %d\n", r);
    kill(c, SIGTERM);                        /* pending while stopped */
    printf("sigterm while stopped: %c\n", state(c));
    kill(c, SIGCONT);
    r = waitpid(c, &st, 0);
    show("sigterm after cont", r, st);

    /* a stopped sleeper stays asleep; its sleep ends on time after SIGCONT */
    int p[2];
    pipe(p);
    c = fork();
    if (c == 0) {
        char b;
        close(p[1]);
        read(p[0], &b, 1);                   /* sleeps in read */
        _exit(b == 'x' ? 7 : 8);
    }
    close(p[0]);
    while (state(c) != 'S') usleep(10000);
    kill(c, SIGSTOP);
    waitpid(c, &st, WUNTRACED);
    write(p[1], "x", 1);                     /* wakes it: it stays stopped */
    usleep(100000);                          /* time it would need to run and exit */
    printf("woken while stopped: %c, waitpid %d\n", state(c), waitpid(c, &st, WNOHANG));
    kill(c, SIGCONT);
    r = waitpid(c, &st, 0);
    show("sleeper after cont", r, st);
    close(p[1]);

    /* SIGTSTP caught, then ignored: no stop */
    pipe(p);
    c = fork();
    if (c == 0) {
        signal(SIGTSTP, on_tstp);
        write(p[1], "r", 1);
        while (!ntstp) ;
        signal(SIGTSTP, SIG_IGN);
        write(p[1], "c", 1);
        for (;;) ;
    }
    char b;
    read(p[0], &b, 1);
    kill(c, SIGTSTP);
    read(p[0], &b, 1);
    printf("sigtstp caught: %c\n", b);
    kill(c, SIGTSTP);                        /* a stop happens as the signal is sent */
    printf("sigtstp ignored: %c\n", state(c));
    kill(c, SIGKILL);
    waitpid(c, &st, 0);
    close(p[0]);
    close(p[1]);

    /* an orphaned group: its parent left, so SIGTSTP does nothing; SIGSTOP still stops */
    pipe(p);
    c = fork();
    if (c == 0) {
        setpgid(0, 0);
        int g = fork();
        if (g == 0) spin();
        write(p[1], &g, sizeof g);
        _exit(0);
    }
    int g;
    read(p[0], &g, sizeof g);
    waitpid(c, &st, 0);
    kill(g, SIGTSTP);
    printf("orphan sigtstp: %c\n", state(g));
    kill(g, SIGSTOP);
    wait_state(g, 'T');
    printf("orphan sigstop: T\n");
    kill(g, SIGKILL);
    while (state(g) && state(g) != 'Z') usleep(10000);
    close(p[0]);
    close(p[1]);

    /* a process with two threads stops and goes on as a whole */
    c = fork();
    if (c == 0) {
        pthread_t t;
        pthread_create(&t, 0, thr, 0);
        spin();
    }
    kill(c, SIGSTOP);
    r = waitpid(c, &st, WUNTRACED);
    show("threads stop", r, st);
    kill(c, SIGCONT);
    r = waitpid(c, &st, WCONTINUED);
    show("threads cont", r, st);
    kill(c, SIGKILL);
    r = waitpid(c, &st, 0);
    show("threads kill", r, st);
    /* a stop not collected before the child continued is not reported
     * (WUNTRACED reports stopped children only); the continue is */
    c = spinner();
    kill(c, SIGSTOP);
    wait_state(c, 'T');
    kill(c, SIGCONT);
    wait_state(c, 'R');
    r = waitpid(c, &st, WUNTRACED | WNOHANG);
    printf("stop after cont: %d\n", r);
    r = waitpid(c, &st, WCONTINUED | WNOHANG);
    show("cont after stop", r, st);
    kill(c, SIGKILL);
    waitpid(c, &st, 0);

    /* a group stopped while a member forks (the copy lets the kernel's
     * lock go): no child of that fork runs on in the stopped group */
    pipe(p);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    c = fork();
    if (c == 0) {
        setpgid(0, 0);
        char *heap = malloc(400 * 4096);     /* a long copy for each fork */
        if (heap) memset(heap, 1, 400 * 4096);
        close(p[0]);
        for (;;) {
            int g = fork();
            if (g == 0) { write(p[1], "g", 1); _exit(0); }
            if (g > 0) waitpid(g, 0, 0);
        }
    }
    setpgid(c, c);
    close(p[1]);
    int ran = 0;
    for (int k = 0; k < 20; k++) {
        usleep(3000 + k * 700);
        kill(-c, SIGSTOP);
        waitpid(c, &st, WUNTRACED);
        while (read(p[0], &b, 1) == 1) ;     /* the grandchildren from before the stop */
        usleep(30000);                       /* time a wrongly running one needs to write */
        if (read(p[0], &b, 1) == 1) ran++;
        kill(-c, SIGCONT);
        waitpid(c, &st, WCONTINUED);
    }
    printf("forks while stopping: %d ran\n", ran);
    kill(-c, SIGKILL);
    waitpid(c, &st, 0);
    close(p[0]);

    /* the terminal, from a child in a group of its own (a background one) */
    struct termios t0, t1;
    if (tcgetattr(0, &t0) == 0) {
        t1 = t0;
        t1.c_lflag |= TOSTOP;
        tcsetattr(0, TCSANOW, &t1);
        for (int k = 0; k < 3; k++) {
            c = fork();
            if (c == 0) {
                setpgid(0, 0);
                if (k == 0) write(1, "not-stopped\n", 12);
                else if (k == 1) tcsetattr(0, TCSANOW, &t0);
                else read(0, &b, 1);
                _exit(9);
            }
            r = waitpid(c, &st, WUNTRACED);
            show(k == 0 ? "tostop write" : k == 1 ? "background tcsetattr" : "background read", r, st);
            kill(c, SIGKILL);
            waitpid(c, &st, 0);
        }
        tcsetattr(0, TCSANOW, &t0);
    }
    /* one write: stdout is unbuffered, and the suite types its next
     * command as soon as it sees this line; the terminal's echo of that
     * type-ahead must not land before the newline */
    write(1, "jobtest done\n", 13);
    return 0;
}
