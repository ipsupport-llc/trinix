/* stdio.c - buffered streams. Files hold trytes, so one "byte" here is
 * one tryte: a whole Unicode character. printf is in printf.c.
 *
 * With threads (<pthread.h>) every call holds its stream's recursive
 * lock (flockfile), the table of streams has a lock of its own, and the
 * fast getc/putc counters stay 0, so the macros go through the locked
 * functions too. fork takes the table's lock; the child, alone, starts
 * with every stream unlocked (as glibc does). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>

#define F_READ   1
#define F_WRITE  2
#define F_LINE   4
#define F_UNBUF  8
#define F_WMODE  16          /* buffer currently holds output */
#define F_TTYCHK 32          /* stdout: whether it is a terminal was looked at */

static FILE fstdin = { 0, F_READ, 0, 0, -1 };
static FILE fstdout = { 1, F_WRITE + F_LINE, 0, 0, -1 };
static FILE fstderr = { 2, F_WRITE + F_UNBUF, 0, 0, -1 };
FILE *stdin = &fstdin;
FILE *stdout = &fstdout;
FILE *stderr = &fstderr;

static FILE *first_files[20], **open_files = first_files;   /* the streams fopen made; grows */
static int nopen = 20;

static int has(int flags, int bit) { return (flags / bit) % 2; }

/* the fast getc/putc counters (stdio.h): reading from the buffer when
 * nothing is pushed back; writing into a fully buffered stream, leaving
 * the last slot to fputc, which flushes */
static void fast(FILE *f)
{
    if (__threaded) { f->rcnt = f->wcnt = 0; return; }
    if (has(f->flags, F_WMODE)) {
        f->rcnt = 0;
        f->wcnt = has(f->flags, F_UNBUF) || has(f->flags, F_LINE) ? 0 : BUFSIZ - 1 - f->n;
        if (f->wcnt < 0) f->wcnt = 0;
    } else {
        f->wcnt = 0;
        f->rcnt = f->unget >= 0 ? 0 : f->n - f->pos;
    }
}

static FILE *fdopen_(int fd, char *mode)
{
    FILE *f = calloc(1, sizeof(FILE));
    if (!f) return 0;
    f->fd = fd;
    f->unget = -1;
    f->flags = mode[0] == 'r' ? F_READ : F_WRITE;
    if (mode[1] == '+' || (mode[1] && mode[2] == '+')) f->flags = F_READ + F_WRITE;
    __stdio_fork_prepare();                 /* the table's lock */
    int i = 0;
    while (i < nopen && open_files[i]) i++;
    if (i == nopen) {                       /* more streams than slots: twice the slots */
        FILE **more = calloc(nopen * 2, sizeof(FILE *));
        if (!more) { __stdio_fork_parent(); free(f); return 0; }
        memcpy(more, open_files, nopen * sizeof(FILE *));
        if (open_files != first_files) free(open_files);
        open_files = more;
        nopen *= 2;
    }
    open_files[i] = f;
    __stdio_fork_parent();
    return f;
}

static int open_flags(char *mode);

FILE *fopen(char *path, char *mode)
{
    int flags = open_flags(mode);
    if (flags < 0) { errno = EINVAL; return 0; }
    int fd = open(path, flags, 0666);
    if (fd < 0) return 0;
    FILE *f = fdopen(fd, mode);
    if (!f) close(fd);
    return f;
}

/* the open flags for a mode ("r", "w+", "ab"...), or -1 */
static int open_flags(char *mode)
{
    int plus = mode[1] == '+' || (mode[1] && mode[2] == '+');
    if (mode[0] == 'r') return plus ? O_RDWR : O_RDONLY;
    if (mode[0] == 'w') return (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC;
    if (mode[0] == 'a') return (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND;
    return -1;
}

static int fflush_(FILE *f);

/* the same stream on another file: its buffer is flushed, its file
 * closed, and stdin, stdout and stderr keep their descriptor numbers
 * (0, 1, 2), which children inherit */
static FILE *freopen_(char *path, char *mode, FILE *f)
{
    int flags = open_flags(mode);
    if (!path || flags < 0) { errno = EINVAL; return 0; }
    fflush_(f);
    int old = f->fd;
    close(old);
    int fd = open(path, flags, 0666);
    if (fd < 0) { f->fd = -1; return 0; }
    if (fd != old && old >= 0 && old <= 2) { dup2(fd, old); close(fd); fd = old; }
    f->fd = fd;
    f->flags = (mode[0] == 'r' ? F_READ : F_WRITE) | (f->flags & (F_LINE | F_UNBUF));
    if (mode[1] == '+' || (mode[1] && mode[2] == '+')) f->flags = (f->flags & (F_LINE | F_UNBUF)) | F_READ | F_WRITE;
    f->eof = f->err = 0;
    f->unget = -1;
    f->n = f->pos = 0;
    fast(f);
    return f;
}

static int flushbuf(FILE *f)
{
    if (has(f->flags, F_WMODE) && f->n > 0) {
        long done = 0;
        while (done < f->n) {
            long r = write(f->fd, f->buf + done, f->n - done);
            if (r <= 0) { f->err = 1; f->n = 0; return EOF; }
            done += r;
        }
    }
    f->n = 0;
    f->pos = 0;
    fast(f);
    return 0;
}

static int fflush_(FILE *f)
{
    if (!f) {                               /* every stream that writes, each under its own lock */
        fflush(stdout);
        fflush(stderr);
        __stdio_fork_prepare();
        for (int i = 0; i < nopen; i++)
            if (open_files[i] && has(open_files[i]->flags, F_WRITE)) fflush(open_files[i]);
        __stdio_fork_parent();
        return 0;
    }
    if (has(f->flags, F_WMODE)) return flushbuf(f);
    return 0;
}

static int fclose_(FILE *f)
{
    int r = fflush_(f);
    if (close(f->fd) < 0) r = EOF;
    return r;
}

/* out of the table, then freed: after its own lock is let go */
static void forget(FILE *f)
{
    __stdio_fork_prepare();
    for (int i = 0; i < nopen; i++) if (open_files[i] == f) open_files[i] = 0;
    __stdio_fork_parent();
    if (f != stdin && f != stdout && f != stderr) free(f);
}

static int fgetc_(FILE *f)
{
    if (f->rcnt > 0) { f->rcnt--; return __stdio_unit(f->buf[f->pos++]); }   /* the fast path */
    if (f->unget >= 0) { int c = f->unget; f->unget = -1; fast(f); return c; }
    if (has(f->flags, F_WMODE)) { flushbuf(f); f->flags -= F_WMODE; }
    if (f->pos >= f->n) {
        if (f == stdin) fflush(stdout);
        long r = read(f->fd, f->buf, BUFSIZ);
        if (r <= 0) {
            if (r < 0) f->err = 1; else f->eof = 1;
            f->n = 0;
            f->pos = 0;
            fast(f);
            return EOF;
        }
        f->n = r;
        f->pos = 0;
    }
    int c = __stdio_unit(f->buf[f->pos++]);
    fast(f);
    return c;
}

#undef getc
#undef getchar
int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }

static int ungetc_(int c, FILE *f)
{
    if (c == EOF) return EOF;
    f->unget = c;
    f->eof = 0;
    f->rcnt = 0;
    return c;
}

/* a line: straight from the buffer, a block at a time */
static char *fgets_(char *s, int n, FILE *f)
{
    int i = 0, c;
    while (i < n - 1) {
        if (f->rcnt > 0) {
            long k = f->rcnt;
            char *b = f->buf + f->pos;
            if (k > n - 1 - i) k = n - 1 - i;
            long j = 0;
            while (j < k && b[j] != '\n') j++;
            if (j < k) j++;                       /* take the newline */
            memcpy(s + i, b, j);
            i += (int)j;
            f->pos += j;
            f->rcnt -= j;
            if (s[i - 1] == '\n') break;
            continue;
        }
        if ((c = fgetc(f)) == EOF) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (i == 0) return 0;
    s[i] = 0;
    return s;
}

/* stdout is line-buffered on a terminal and fully buffered otherwise
 * (a file or a pipe), decided on its first output as C stdio does */
static void stdout_mode(FILE *f)
{
    if (f != &fstdout || has(f->flags, F_TTYCHK)) return;
    f->flags += F_TTYCHK;
    int e = errno;
    if (has(f->flags, F_LINE) && !isatty(f->fd)) f->flags -= F_LINE;
    errno = e;
}

static int fputc_(int c, FILE *f)
{
    if (f->wcnt > 0) { f->wcnt--; f->buf[f->n++] = (char)c; return c; }   /* the fast path */
    stdout_mode(f);
    if (!has(f->flags, F_WMODE)) {
        if (f->pos < f->n) lseek(f->fd, f->pos - f->n, SEEK_CUR);   /* drop read-ahead */
        f->n = 0;
        f->pos = 0;
        f->flags += F_WMODE;
    }
    f->buf[f->n++] = c;
    if (f->n >= BUFSIZ || has(f->flags, F_UNBUF) || (c == '\n' && has(f->flags, F_LINE))) {
        if (flushbuf(f) == EOF) return EOF;
    } else fast(f);
    return c;
}

#undef putc
#undef putchar
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }

static int fputs_(char *s, FILE *f)
{
    while (*s) {
        if (f->wcnt > 0) {                        /* a block into the buffer */
            long k = 0;
            while (s[k] && k < f->wcnt) k++;
            memcpy(f->buf + f->n, s, k);
            f->n += k;
            f->wcnt -= k;
            s += k;
            continue;
        }
        if (fputc(*s++, f) == EOF) return EOF;
    }
    return 0;
}

int puts(char *s)
{
    if (fputs(s, stdout) == EOF) return EOF;
    return fputc('\n', stdout);
}

static size_t fread_(void *p, size_t size, size_t n, FILE *f)
{
    char *d = p;
    size_t total = size * n, i = 0;
    while (i < total) {
        if (f->rcnt > 0) {
            long k = f->rcnt < (long)(total - i) ? f->rcnt : (long)(total - i);
            memcpy(d + i, f->buf + f->pos, k);
            f->pos += k;
            f->rcnt -= k;
            i += k;
            continue;
        }
        int c = fgetc(f);
        if (c == EOF && (f->eof || f->err)) break;   /* a tryte can be -1 too */
        d[i++] = c;
    }
    return size ? i / size : 0;
}

static size_t fwrite_(void *p, size_t size, size_t n, FILE *f)
{
    stdout_mode(f);
    char *s = p;
    size_t total = size * n, i = 0;
    while (i < total) {
        if (f->wcnt > 0) {
            long k = f->wcnt < (long)(total - i) ? f->wcnt : (long)(total - i);
            memcpy(f->buf + f->n, s + i, k);
            f->n += k;
            f->wcnt -= k;
            i += k;
            continue;
        }
        if (fputc(s[i], f) == EOF && f->err) break;   /* -1 is a tryte too */
        i++;
    }
    return size ? i / size : 0;
}

static int fseek_(FILE *f, long off, int whence)
{
    int writing = has(f->flags, F_WMODE);
    if (writing) {
        if (flushbuf(f) == EOF) { fast(f); return -1; }
    } else if (whence == SEEK_CUR) off -= f->n - f->pos;
    if (lseek(f->fd, off, whence) < 0) return -1;
    if (writing) f->flags -= F_WMODE;
    f->n = 0;
    f->pos = 0;
    f->unget = -1;
    f->eof = 0;
    fast(f);
    return 0;
}

static long ftell_(FILE *f)
{
    long p = lseek(f->fd, 0, SEEK_CUR);
    if (p < 0) return -1;
    if (has(f->flags, F_WMODE)) return p + f->n;
    return p - (f->n - f->pos) - (f->unget >= 0);
}

void rewind(FILE *f) { fseek(f, 0, SEEK_SET); f->err = 0; }
int feof(FILE *f) { return f->eof; }
int ferror(FILE *f) { return f->err; }
void clearerr(FILE *f) { f->eof = 0; f->err = 0; }
int fileno(FILE *f) { return f->fd; }
int remove(char *path) { return unlink(path); }

static char *errs[] = {
    "Success", "Operation not permitted", "No such file or directory", "No such process",
    "Interrupted", "I/O error", "No such device or address", "Argument list too long",
    "Exec format error", "Bad file descriptor", "No child processes", "Try again",
    "Out of memory", "Permission denied", "Bad address", "Block device required",
    "Device or resource busy", "File exists", "Cross-device link", "No such device",
    "Not a directory", "Is a directory", "Invalid argument", "Too many open files in system",
    "Too many open files", "Not a terminal", "Text file busy", "File too large",
    "No space left on device", "Illegal seek", "Read-only file system", "Too many links",
    "Broken pipe", "Numerical argument out of domain", "Result out of range",
    "Resource deadlock avoided", "File name too long", "No locks available",
    "Function not implemented", "Directory not empty", "Too many levels of symbolic links"
};

/* the network's, 88..115 (Linux numbers) */
static char *neterrs[] = {
    "Socket operation on non-socket", "Destination address required", "Message too long",
    "Protocol wrong type for socket", "Protocol not available", "Protocol not supported",
    "Socket type not supported", "Operation not supported", "Protocol family not supported",
    "Address family not supported by protocol", "Address already in use",
    "Cannot assign requested address", "Network is down", "Network is unreachable",
    "Network dropped connection on reset", "Software caused connection abort",
    "Connection reset by peer", "No buffer space available",
    "Transport endpoint is already connected", "Transport endpoint is not connected",
    "Cannot send after transport endpoint shutdown", "Too many references",
    "Connection timed out", "Connection refused", "Host is down", "No route to host",
    "Operation already in progress", "Operation now in progress"
};

char *strerror(int e)
{
    if (e >= 88 && e <= 115) return neterrs[e - 88];
    if (e == ECANCELED) return "Operation canceled";
    if (e == EUCLEAN) return "File system needs cleaning (fsck)";
    if (e < 0 || e >= (int)(sizeof(errs) / sizeof(errs[0]))) return "Unknown error";
    return errs[e];
}

void perror(char *s)
{
    if (s && *s) fprintf(stderr, "%s: %s\n", s, strerror(errno));
    else fprintf(stderr, "%s\n", strerror(errno));
}

/* getdelim/getline: grow *line as needed; returns length or -1 at EOF */
static long getdelim_(char **line, size_t *cap, int delim, FILE *f)
{
    long n = 0;
    int c;
    if (!*line || *cap <= 0) { *cap = 128; *line = malloc(*cap); if (!*line) return -1; }
    while ((c = fgetc(f)) != EOF) {
        if (n + 2 > *cap) {
            long nc = *cap * 2;
            char *nl = realloc(*line, nc);
            if (!nl) return -1;
            *line = nl;
            *cap = nc;
        }
        (*line)[n++] = c;
        if (c == delim) break;
    }
    if (n == 0 && c == EOF) return -1;
    (*line)[n] = 0;
    return n;
}

long getline(char **line, size_t *cap, FILE *f) { return getdelim(line, cap, '\n', f); }

/* buffering mode only: each FILE has its own fixed buffer */
static int setvbuf_(FILE *f, char *buf, int mode, size_t size)
{
    fflush(f);
    if (!has(f->flags, F_TTYCHK)) f->flags += F_TTYCHK;    /* the program chose */
    if (has(f->flags, F_LINE)) f->flags -= F_LINE;
    if (has(f->flags, F_UNBUF)) f->flags -= F_UNBUF;
    if (mode == _IOLBF) f->flags += F_LINE;
    if (mode == _IONBF) f->flags += F_UNBUF;
    fast(f);
    return 0;
}

void setbuf(FILE *f, char *buf) { setvbuf(f, buf, buf ? _IOFBF : _IONBF, BUFSIZ); }
void setlinebuf(FILE *f) { setvbuf(f, 0, _IOLBF, 0); }

/* ---- the locks: one per stream, recursive; one for the table ---- */
static int tablelk;

void flockfile(FILE *f)
{
    if (!__threaded) return;
    int me = (int)(long)__self();
    if (__casi(&f->lkowner, 0, 0) == me) { f->lkdepth++; return; }
    __lockw(&f->lk);
    __casi(&f->lkowner, 0, me);
    f->lkdepth = 1;
}

int ftrylockfile(FILE *f)
{
    if (!__threaded) return 0;
    int me = (int)(long)__self();
    if (__casi(&f->lkowner, 0, 0) == me) { f->lkdepth++; return 0; }
    if (__casi(&f->lk, 0, 1) != 0) return -1;
    __casi(&f->lkowner, 0, me);
    f->lkdepth = 1;
    return 0;
}

void funlockfile(FILE *f)
{
    if (!__threaded || --f->lkdepth > 0) return;
    __casi(&f->lkowner, f->lkowner, 0);
    __unlockw(&f->lk);
}

void __stdio_fork_prepare(void) { if (__threaded) __lockw(&tablelk); }
void __stdio_fork_parent(void) { if (__threaded) __unlockw(&tablelk); }

/* the first thread: the fast counters go to 0 */
void __stdio_threaded(void)
{
    stdin->rcnt = stdin->wcnt = stdout->rcnt = stdout->wcnt = stderr->rcnt = stderr->wcnt = 0;
    for (int i = 0; i < nopen; i++) if (open_files[i]) open_files[i]->rcnt = open_files[i]->wcnt = 0;
}

/* a child of fork: alone, so no stream is anyone's; the table's lock
 * was the forking thread's */
static void unlocked(FILE *f) { f->lk = f->lkowner = f->lkdepth = 0; }
void __stdio_atfork(void)
{
    tablelk = 0;
    unlocked(stdin); unlocked(stdout); unlocked(stderr);
    for (int i = 0; i < nopen; i++) if (open_files[i]) unlocked(open_files[i]);
}

/* exit's and abort's flush: what waits in the buffers goes out without
 * taking any lock, so a thread blocked in a read (holding its stream)
 * cannot hold the exit up */
void __stdio_exit(void)
{
    flushbuf(stdout);
    flushbuf(stderr);
    for (int i = 0; i < nopen; i++) if (open_files[i] && has(open_files[i]->flags, F_WMODE)) flushbuf(open_files[i]);
}

#define LOCKED(T, call) { T r_; flockfile(f); r_ = call; funlockfile(f); return r_; }
FILE *fdopen(int fd, char *mode) { return fdopen_(fd, mode); }
FILE *freopen(char *path, char *mode, FILE *f) LOCKED(FILE *, freopen_(path, mode, f))
int fflush(FILE *f) { if (!f) return fflush_(0); LOCKED(int, fflush_(f)) }
int fclose(FILE *f)
{
    flockfile(f);
    int r = fclose_(f);
    funlockfile(f);
    forget(f);
    return r;
}
int fgetc(FILE *f) LOCKED(int, fgetc_(f))
int ungetc(int c, FILE *f) LOCKED(int, ungetc_(c, f))
char *fgets(char *s, int n, FILE *f) LOCKED(char *, fgets_(s, n, f))
int fputc(int c, FILE *f) LOCKED(int, fputc_(c, f))
int fputs(char *s, FILE *f) LOCKED(int, fputs_(s, f))
size_t fread(void *p, size_t size, size_t n, FILE *f) LOCKED(size_t, fread_(p, size, n, f))
size_t fwrite(void *p, size_t size, size_t n, FILE *f) LOCKED(size_t, fwrite_(p, size, n, f))
int fseek(FILE *f, long off, int whence) LOCKED(int, fseek_(f, off, whence))
long ftell(FILE *f) LOCKED(long, ftell_(f))
int fgetpos(FILE *f, fpos_t *pos)
{
    long off = ftell(f);
    if (off < 0) return -1;
    *pos = off;
    return 0;
}
int fsetpos(FILE *f, const fpos_t *pos) { return fseek(f, *pos, SEEK_SET); }
long getdelim(char **line, size_t *cap, int delim, FILE *f) LOCKED(long, getdelim_(line, cap, delim, f))
int setvbuf(FILE *f, char *buf, int mode, size_t size) LOCKED(int, setvbuf_(f, buf, mode, size))
/* the caller holds the stream (flockfile) */
int getc_unlocked(FILE *f) { return fgetc_(f); }
int getchar_unlocked(void) { return fgetc_(stdin); }
int putc_unlocked(int c, FILE *f) { return fputc_(c, f); }
int putchar_unlocked(int c) { return fputc_(c, stdout); }
