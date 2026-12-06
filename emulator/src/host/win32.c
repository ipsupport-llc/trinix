/* win32.c - host.h on Windows 10 and later (x64, arm64).
 *
 * Only sockets can be waited on together (WSAPoll), so wake pairs are
 * connected loopback sockets, and a thread reads the console (UTF-16
 * from ReadConsoleW, turned into UTF-8) or a redirected stdin (bytes
 * from ReadFile) into such a pair: the emulator sees the same byte
 * stream as from a POSIX terminal, VT escape sequences included. */
#include "../host.h"
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

static HANDLE hin, hout;
static DWORD in_mode0, out_mode0;
static int in_console, out_console, out_saved;
static UINT in_cp0, out_cp0;
static LONG power;
static BOOL WINAPI on_ctrl(DWORD type);

void host_rearm_power(void)
{
    InterlockedCompareExchange(&power, 1, 2);
}

int host_take_power(void)
{
    return InterlockedCompareExchange(&power, 2, 1) == 1;
}

static void restore_out(void)
{
    fflush(stdout);
    if (out_saved) SetConsoleMode(hout, out_mode0);
    if (out_cp0) SetConsoleOutputCP(out_cp0);
}

void host_init(void)
{
    SetConsoleCtrlHandler(on_ctrl, TRUE);
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    hin = GetStdHandle(STD_INPUT_HANDLE);
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD m;
    in_console = GetConsoleMode(hin, &m) != 0;
    out_console = GetConsoleMode(hout, &out_mode0) != 0;
    if (out_console) {               /* the guest speaks UTF-8 and VT escape sequences */
        out_cp0 = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
        out_saved = SetConsoleMode(hout, out_mode0 | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
        atexit(restore_out);
    }
}

/* ---------- time ---------- */

double host_now_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

double host_cpu_ms(void)
{
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0;
    ULARGE_INTEGER a, b;
    a.LowPart = k.dwLowDateTime; a.HighPart = k.dwHighDateTime;
    b.LowPart = u.dwLowDateTime; b.HighPart = u.dwHighDateTime;
    return (double)(a.QuadPart + b.QuadPart) / 1e4;      /* 100 ns units */
}

/* ---------- console ---------- */

static int raw_on;
static void (*before)(void);

int host_in_tty(void) { return in_console; }
int host_out_tty(void) { return out_console; }
int host_tty_is_raw(void) { return raw_on; }

static void tty_restore(void)
{
    if (before) { void (*f)(void) = before; before = NULL; f(); }
    if (raw_on) {
        SetConsoleMode(hin, in_mode0);
        if (in_cp0) SetConsoleCP(in_cp0);
        raw_on = 0;
    }
}

static BOOL WINAPI on_ctrl(DWORD type)
{
    if (type == CTRL_CLOSE_EVENT || type == CTRL_SHUTDOWN_EVENT || type == CTRL_LOGOFF_EVENT) {
        if (InterlockedCompareExchange(&power, 1, 0) == 0)
            Sleep(INFINITE);         /* wait for guest exit, subject to the Windows timeout */
        return FALSE;
    }
    tty_restore();
    restore_out();
    return FALSE;                    /* and the default: the process ends */
}

/* raw: no echo, no line editing, ^C as a character; keys arrive as VT
 * sequences (arrows, function keys), as from a POSIX terminal */
void host_tty_raw(int vmin0, void (*before_restore)(void))
{
    (void)vmin0;                     /* reads never block here: the reader thread does */
    before = before_restore;
    if (!in_console || !GetConsoleMode(hin, &in_mode0)) return;
    DWORD m = in_mode0 & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
    if (!SetConsoleMode(hin, m | ENABLE_VIRTUAL_TERMINAL_INPUT)) return;
    in_cp0 = GetConsoleCP();
    SetConsoleCP(CP_UTF8);
    raw_on = 1;
    atexit(tty_restore);
}

static int con_pair[2] = { -1, -1 };
static pthread_t con_thr;

static int send_all(int fd, const char *p, int n)
{
    while (n > 0) {
        int k = send((SOCKET)fd, p, n, 0);
        if (k <= 0) return 0;
        p += k;
        n -= k;
    }
    return 1;
}

/* UTF-16 from the console to UTF-8; a surrogate pair may be cut between
 * two reads, so the high half waits in *hi */
static int utf8_of(const WCHAR *w, int n, char *out, WCHAR *hi)
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        uint32_t c = w[i];
        if (c >= 0xD800 && c < 0xDC00) { *hi = (WCHAR)c; continue; }
        if (c >= 0xDC00 && c < 0xE000) {
            if (!*hi) continue;
            c = 0x10000 + ((uint32_t)(*hi - 0xD800) << 10) + (c - 0xDC00);
            *hi = 0;
        }
        if (c < 0x80) out[k++] = (char)c;
        else if (c < 0x800) { out[k++] = (char)(0xC0 | c >> 6); out[k++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) {
            out[k++] = (char)(0xE0 | c >> 12);
            out[k++] = (char)(0x80 | (c >> 6 & 0x3F));
            out[k++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[k++] = (char)(0xF0 | c >> 18);
            out[k++] = (char)(0x80 | (c >> 12 & 0x3F));
            out[k++] = (char)(0x80 | (c >> 6 & 0x3F));
            out[k++] = (char)(0x80 | (c & 0x3F));
        }
    }
    return k;
}

static void *con_reader(void *arg)
{
    (void)arg;
    int fd = con_pair[1];
    if (in_console) {
        WCHAR w[256], hi = 0;
        char b[256 * 4];
        for (;;) {
            DWORD n = 0;
            if (!ReadConsoleW(hin, w, 256, &n, NULL)) break;
            if (n == 0) continue;
            int k = utf8_of(w, (int)n, b, &hi);
            if (k && !send_all(fd, b, k)) break;
        }
    } else {
        char b[4096];
        for (;;) {
            DWORD n = 0;
            if (!ReadFile(hin, b, sizeof b, &n, NULL) || n == 0) break;   /* the end of a pipe or file */
            if (!send_all(fd, b, (int)n)) break;
        }
    }
    shutdown((SOCKET)fd, SD_SEND);   /* the reader sees the end of input */
    return NULL;
}

#ifndef DISABLE_NEWLINE_AUTO_RETURN
#define DISABLE_NEWLINE_AUTO_RETURN 0x0008
#endif
static int out_cr;

/* the console's own LF -> CR LF off (host.h): the guest's bare LF stays one */
static void out_init(void)
{
    DWORD m;
    if (out_cr || !out_saved || !GetConsoleMode(hout, &m)) return;
    fflush(stdout);
    if (SetConsoleMode(hout, m | DISABLE_NEWLINE_AUTO_RETURN)) out_cr = 1;
}

int host_out_cr(void) { return out_cr; }

void host_out_cooked(void)
{
    fflush(stdout);
    if (out_cr) SetConsoleMode(hout, out_mode0 | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

void host_con_init(void)
{
    out_init();
    if (con_pair[0] >= 0 || !host_pair(con_pair)) return;
    u_long blocking = 0;             /* the thread's end may wait */
    ioctlsocket((SOCKET)con_pair[1], FIONBIO, &blocking);
    if (pthread_create(&con_thr, NULL, con_reader, NULL) != 0) { host_pair_close(con_pair); return; }
    pthread_detach(con_thr);
}

int host_con_fd(void) { return con_pair[0]; }

long host_con_read(void *buf, long n)
{
    if (con_pair[0] < 0) return 0;
    int k = recv((SOCKET)con_pair[0], buf, (int)n, 0);
    if (k > 0) return k;
    if (k == 0) return 0;
    return WSAGetLastError() == WSAEWOULDBLOCK ? -1 : 0;
}

long host_con_read_wait(void *buf, long n)
{
    for (;;) {
        long k = host_con_read(buf, n);
        if (k >= 0) return k;
        struct pollfd p = { (SOCKET)con_pair[0], POLLIN, 0 };
        WSAPoll(&p, 1, -1);
    }
}

int host_term_size(int *rows, int *cols)
{
    CONSOLE_SCREEN_BUFFER_INFO i;
    if (!out_console || !GetConsoleScreenBufferInfo(hout, &i)) return 0;
    *rows = i.srWindow.Bottom - i.srWindow.Top + 1;
    *cols = i.srWindow.Right - i.srWindow.Left + 1;
    return *rows > 0 && *cols > 0;
}

void host_drain_out(void) { fflush(stdout); }
void host_on_dump(void (*fn)(void)) { (void)fn; }

/* ---------- waiting ---------- */

/* WSAPoll on the entries with a socket; with none, a plain sleep */
int host_poll(struct pollfd *p, int n, int ms)
{
    struct pollfd sq[16], *q = sq;
    int smap[16], *map = smap, k = 0;
    if (n > 16) {                    /* the gateway: up to a thousand sockets */
        q = malloc(sizeof *q * (size_t)n);
        map = malloc(sizeof *map * (size_t)n);
        if (!q || !map) { free(q); free(map); return -1; }
    }
    for (int i = 0; i < n; i++) {
        p[i].revents = 0;
        if ((int)p[i].fd < 0) continue;
        q[k] = p[i];
        map[k++] = i;
    }
    int r = 0;
    if (!k) Sleep(ms < 0 ? INFINITE : (DWORD)ms);
    else {
        r = WSAPoll(q, (ULONG)k, ms);
        for (int j = 0; j < k && r > 0; j++) p[map[j]].revents = q[j].revents;
    }
    if (q != sq) { free(q); free(map); }
    return r < 0 ? -1 : r;
}

/* two connected loopback sockets: fd[0] to read, fd[1] to write */
int host_pair(int fd[2])
{
    SOCKET l = socket(AF_INET, SOCK_STREAM, 0), a = INVALID_SOCKET, c = INVALID_SOCKET;
    struct sockaddr_in sa;
    int len = sizeof sa;
    fd[0] = fd[1] = -1;
    if (l == INVALID_SOCKET) return 0;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(l, (struct sockaddr *)&sa, sizeof sa) || listen(l, 1) ||
        getsockname(l, (struct sockaddr *)&sa, &len)) goto fail;
    c = socket(AF_INET, SOCK_STREAM, 0);
    if (c == INVALID_SOCKET || connect(c, (struct sockaddr *)&sa, sizeof sa)) goto fail;
    a = accept(l, NULL, NULL);
    if (a == INVALID_SOCKET) goto fail;
    closesocket(l);
    int one = 1;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    fd[0] = (int)a;
    fd[1] = (int)c;
    sock_nonblock(fd[0]);
    sock_nonblock(fd[1]);
    return 1;
fail:
    if (c != INVALID_SOCKET) closesocket(c);
    closesocket(l);
    return 0;
}

void host_pair_close(int fd[2])
{
    for (int i = 0; i < 2; i++) if (fd[i] >= 0) { closesocket((SOCKET)fd[i]); fd[i] = -1; }
}

void host_ping(int fd)
{
    char c = 1;
    if (fd >= 0) send((SOCKET)fd, &c, 1, 0);    /* would block: a wake is pending already */
}

void host_drain(int fd)
{
    char b[64];
    if (fd < 0) return;
    while (recv((SOCKET)fd, b, sizeof b, 0) > 0) ;
}

/* ---------- sockets ---------- */

int sock_open(int type, int proto)
{
    SOCKET s = socket(AF_INET, type, proto);
    return s == INVALID_SOCKET ? -1 : (int)s;
}

void sock_nonblock(int fd)
{
    u_long on = 1;
    ioctlsocket((SOCKET)fd, FIONBIO, &on);
    SetHandleInformation((HANDLE)(uintptr_t)fd, HANDLE_FLAG_INHERIT, 0);
}

void sock_close(int fd) { if (fd >= 0) closesocket((SOCKET)fd); }

int sock_again(void)
{
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
}

int sock_connecting(void)
{
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}

int sock_accept(int fd)
{
    SOCKET s = accept((SOCKET)fd, NULL, NULL);
    return s == INVALID_SOCKET ? -1 : (int)s;
}

/* ---------- the host ---------- */

int host_entropy(void *buf, size_t n)
{
    return BCryptGenRandom(NULL, buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

static const char *arch_name(USHORT m)
{
    return m == IMAGE_FILE_MACHINE_ARM64 ? "arm64" : m == IMAGE_FILE_MACHINE_AMD64 ? "x86_64" : "unknown";
}

/* "<cpu> (Windows <the machine's arch>)", and the build's arch when
 * the machine runs it emulated (an x64 build on arm64) */
const char *host_desc(void)
{
    static char d[256];
    char cpu[160] = "";
    DWORD n = sizeof cpu;
    const char *key = "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
    if (d[0]) return d;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, key, "ProcessorNameString", RRF_RT_REG_SZ, NULL, cpu, &n) != ERROR_SUCCESS) {
        n = sizeof cpu;                          /* virtual machines may have only the identifier */
        if (RegGetValueA(HKEY_LOCAL_MACHINE, key, "Identifier", RRF_RT_REG_SZ, NULL, cpu, &n) != ERROR_SUCCESS)
            cpu[0] = 0;
    }
    USHORT pm = 0, nm = 0;
#if defined(__aarch64__)
    USHORT self = IMAGE_FILE_MACHINE_ARM64;
#else
    USHORT self = IMAGE_FILE_MACHINE_AMD64;
#endif
    /* IsWow64Process2 (Windows 10 1709 and later), looked up at run time */
    typedef BOOL (WINAPI *wow2_fn)(HANDLE, USHORT *, USHORT *);
    wow2_fn wow2 = (wow2_fn)(void (*)(void))GetProcAddress(GetModuleHandleA("kernel32.dll"), "IsWow64Process2");
    if (!wow2 || !wow2(GetCurrentProcess(), &pm, &nm)) nm = self;
    char *t = cpu;
    while (*t == ' ') t++;                       /* the registry pads some names */
    if (nm == self) snprintf(d, sizeof d, "%s (Windows %s)", *t ? t : "unknown CPU", arch_name(nm));
    else snprintf(d, sizeof d, "%s (Windows %s, %s emulated)", *t ? t : "unknown CPU", arch_name(nm), arch_name(self));
    return d;
}

/* the first IPv4 DNS server of the host's configuration */
int host_dns(uint32_t *ip)
{
    ULONG len = 0;
    if (GetNetworkParams(NULL, &len) != ERROR_BUFFER_OVERFLOW) return 0;
    FIXED_INFO *fi = malloc(len);
    int ok = 0;
    if (fi && GetNetworkParams(fi, &len) == NO_ERROR) {
        for (IP_ADDR_STRING *a = &fi->DnsServerList; a && !ok; a = a->Next) {
            struct in_addr in;
            if (inet_pton(AF_INET, a->IpAddress.String, &in) == 1 && in.s_addr) {
                *ip = ntohl(in.s_addr);
                ok = 1;
            }
        }
    }
    free(fi);
    return ok;
}

int host_rename(const char *from, const char *to)
{
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
}

int host_fsync(FILE *f)
{
    return fflush(f) == 0 && FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(f)));
}
