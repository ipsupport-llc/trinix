/* posix.c - host.h on macOS and Linux */
#include "../host.h"
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <fcntl.h>
#include <time.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <sys/random.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

/* ---------- time ---------- */

double host_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

double host_cpu_ms(void)
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_utime.tv_sec * 1000.0 + ru.ru_utime.tv_usec / 1000.0 +
           ru.ru_stime.tv_sec * 1000.0 + ru.ru_stime.tv_usec / 1000.0;
}

/* ---------- console ---------- */

static struct termios saved;
static int raw_on, vmin0_on;
static void (*before)(void);

int host_in_tty(void) { return isatty(STDIN_FILENO); }
int host_out_tty(void) { return isatty(STDOUT_FILENO); }
int host_tty_is_raw(void) { return raw_on; }

/* the output's ONLCR, taken over by host_con_init (host.h) */
static tcflag_t out_oflag;
static int out_owned, out_cr;

void host_out_cooked(void)
{
    struct termios t;
    if (!out_owned || tcgetattr(STDOUT_FILENO, &t)) return;
    fflush(stdout);
    t.c_oflag = out_oflag;
    tcsetattr(STDOUT_FILENO, TCSANOW, &t);     /* not TCSADRAIN: a reader that stopped reading would hold us */
}

int host_out_cr(void) { return out_cr; }

static void tty_restore(void)
{
    if (before) before();
    if (raw_on) tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    host_out_cooked();      /* last: stdin's saved modes may be the same terminal's, taken after */
}

/* 0: no request, 1: pending, 2: delivered. A second request ends the
 * emulator even when the first one has already reached the guest. */
static sig_atomic_t power;

void host_rearm_power(void)
{
    sig_atomic_t delivered = 2;
    __atomic_compare_exchange_n(&power, &delivered, 1, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

int host_take_power(void)
{
    sig_atomic_t pending = 1;
    return __atomic_compare_exchange_n(&power, &pending, 2, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static void on_sig(int s)
{
    sig_atomic_t idle = 0;
    if (s != SIGINT &&
        __atomic_compare_exchange_n(&power, &idle, 1, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    if (raw_on) tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    struct termios t;
    if (out_owned && !tcgetattr(STDOUT_FILENO, &t)) {
        t.c_oflag = out_oflag;
        tcsetattr(STDOUT_FILENO, TCSANOW, &t);
    }
    signal(s, SIG_DFL);
    raise(s);
}

void host_init(void)
{
    struct sigaction sa = {0};
    sa.sa_handler = on_sig;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
}

/* raw: no echo, no line editing, ^C and ^Z to the guest; with vmin0 a
 * read returns at once even with nothing to give */
void host_tty_raw(int vmin0, void (*before_restore)(void))
{
    before = before_restore;
    if (!isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &saved)) return;
    raw_on = 1;
    atexit(tty_restore);
    struct termios t = saved;
    t.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);   /* IEXTEN: ^O (discard) and ^V (lnext) reach the guest */
    t.c_iflag &= ~(ICRNL | IXON);
    if (vmin0) {
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        vmin0_on = 1;
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
}

/* stdout a terminal: its own LF -> CR LF off, so a guest's bare LF stays
 * one; the emulator writes the CR when the guest's console asks for it */
static void out_init(void)
{
    struct termios t;
    if (out_cr || !isatty(STDOUT_FILENO) || tcgetattr(STDOUT_FILENO, &t)) return;
    out_oflag = t.c_oflag;
    if ((t.c_oflag & OPOST) && (t.c_oflag & ONLCR)) {
        t.c_oflag &= ~ONLCR;
        if (tcsetattr(STDOUT_FILENO, TCSANOW, &t)) return;
        out_owned = 1;
        atexit(host_out_cooked);
    }
    out_cr = 1;
}

/* stdin stays blocking: on a terminal it is the same open file as
 * stdout, and O_NONBLOCK on it made a write to a terminal that was not
 * reading fast enough fail with EAGAIN, so stdio dropped part of the
 * guest's output (a full-screen frame lost its end until the next key).
 * host_con_read asks poll first instead. */
void host_con_init(void)
{
    out_init();
}

int host_con_fd(void) { return STDIN_FILENO; }

long host_con_read(void *buf, long n)
{
    struct pollfd p = { STDIN_FILENO, POLLIN, 0 };
    int r = poll(&p, 1, 0);
    if (r == 0 || (r < 0 && errno == EINTR)) return -1;     /* nothing yet */
    if (r < 0) return 0;
    ssize_t k = read(STDIN_FILENO, buf, (size_t)n);
    if (k > 0) return (long)k;
    if (k == 0) return vmin0_on ? -1 : 0;   /* VMIN 0: a raw terminal with nothing to give */
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? -1 : 0;
}

long host_con_read_wait(void *buf, long n)
{
    for (;;) {
        long k = host_con_read(buf, n);
        if (k >= 0) return k;
        struct pollfd p = { STDIN_FILENO, POLLIN, 0 };
        poll(&p, 1, -1);
    }
}

int host_term_size(int *rows, int *cols)
{
    struct winsize w;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) != 0 || !w.ws_row || !w.ws_col) return 0;
    *rows = w.ws_row;
    *cols = w.ws_col;
    return 1;
}

/* when the emulator exits its pty goes away, and on macOS what the
 * reader had not read yet is lost ("trinix: shutdown", say): wait until
 * the output queue is empty, two seconds at most */
void host_drain_out(void)
{
    fflush(stdout);
#ifdef TIOCOUTQ
    if (!isatty(STDOUT_FILENO)) return;
    for (int i = 0; i < 200; i++) {
        int n = 0;
        if (ioctl(STDOUT_FILENO, TIOCOUTQ, &n) < 0 || n <= 0) return;
        struct timespec ts = { 0, 10000000 };
        nanosleep(&ts, 0);
    }
#endif
}

static void (*dump_fn)(void);
static void on_usr1(int s) { (void)s; if (dump_fn) dump_fn(); }
void host_on_dump(void (*fn)(void)) { dump_fn = fn; signal(SIGUSR1, on_usr1); }

/* ---------- waiting ---------- */

int host_poll(struct pollfd *p, int n, int ms) { return poll(p, (nfds_t)n, ms); }

int host_pair(int fd[2])
{
    if (pipe(fd) < 0) { fd[0] = fd[1] = -1; return 0; }
    for (int i = 0; i < 2; i++) {
        int fl = fcntl(fd[i], F_GETFL);
        if (fl < 0 || fcntl(fd[i], F_SETFL, fl | O_NONBLOCK) < 0 || fcntl(fd[i], F_SETFD, FD_CLOEXEC) < 0) {
            host_pair_close(fd);
            return 0;
        }
    }
    return 1;
}

void host_pair_close(int fd[2])
{
    for (int i = 0; i < 2; i++) if (fd[i] >= 0) { close(fd[i]); fd[i] = -1; }
}

void host_ping(int fd)
{
    char c = 1;
    if (fd < 0) return;
    while (write(fd, &c, 1) < 0 && errno == EINTR) ;
}

void host_drain(int fd)
{
    char b[64];
    ssize_t n;
    if (fd < 0) return;
    do n = read(fd, b, sizeof b);
    while (n > 0 || (n < 0 && errno == EINTR));
}

/* ---------- sockets ---------- */

int sock_open(int type, int proto) { return socket(AF_INET, type, proto); }

void sock_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}

void sock_close(int fd) { if (fd >= 0) close(fd); }
int  sock_again(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
int  sock_connecting(void) { return errno == EINPROGRESS; }
int  sock_accept(int fd) { return accept(fd, NULL, NULL); }

/* ---------- the host ---------- */

/* the kernel's CSPRNG; getentropy gives at most 256 bytes a call */
int host_entropy(void *buf, size_t n)
{
    unsigned char *p = buf;
    while (n) {
        size_t k = n < 256 ? n : 256;
        if (getentropy(p, k) != 0) return 0;
        p += k;
        n -= k;
    }
    return 1;
}

const char *host_desc(void)
{
    static char d[256];
    char cpu[160] = "";
    struct utsname u;
    if (d[0]) return d;
#ifdef __APPLE__
    size_t n = sizeof cpu;
    if (sysctlbyname("machdep.cpu.brand_string", cpu, &n, NULL, 0) != 0) cpu[0] = 0;
#else
    FILE *f = fopen("/proc/cpuinfo", "r");
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
        char *c = strchr(line, ':');
        if (c && !strncmp(line, "model name", 10)) {
            snprintf(cpu, sizeof cpu, "%s", c + 2);
            cpu[strcspn(cpu, "\n")] = 0;
            break;
        }
    }
    if (f) fclose(f);
#endif
    if (uname(&u) != 0) memset(&u, 0, sizeof u);
    snprintf(d, sizeof d, "%s (%s %s)", cpu[0] ? cpu : "unknown CPU", u.sysname, u.machine);
    return d;
}

/* the first IPv4 nameserver of /etc/resolv.conf */
int host_dns(uint32_t *ip)
{
    char line[256], s[64];
    struct in_addr a;
    int ok = 0;
    FILE *f = fopen("/etc/resolv.conf", "r");
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, " nameserver %63s", s) == 1 && inet_pton(AF_INET, s, &a) == 1) {
            *ip = ntohl(a.s_addr);
            ok = 1;
            break;
        }
    if (f) fclose(f);
    return ok;
}

int host_rename(const char *from, const char *to) { return rename(from, to); }

/* macOS's fsync leaves the writes in the drive's own cache; F_FULLFSYNC
 * flushes that too. A file system without it gets fsync */
int host_fsync(FILE *f)
{
    if (fflush(f) != 0) return 0;
#ifdef F_FULLFSYNC
    if (fcntl(fileno(f), F_FULLFSYNC) == 0) return 1;
#endif
    return fsync(fileno(f)) == 0;
}
