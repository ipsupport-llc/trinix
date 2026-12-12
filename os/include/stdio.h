#ifndef _STDIO_H
#define _STDIO_H
#include <stddef.h>
#include <stdarg.h>
#include <limits.h>
#define EOF (-1)
#ifdef __trivm__
#define BUFSIZ 2187          /* one disk block */
#else
#define BUFSIZ 8192          /* two disk blocks: a read or write call costs more than the copy */
#endif
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
typedef struct _file {
    int fd, flags, eof, err, unget;
    long n, pos;            /* buffered characters / read position */
    char buf[BUFSIZ];
    long rcnt, wcnt;        /* fast getc/putc: characters ready, room left */
    int lk, lkowner, lkdepth;   /* the stream's own recursive lock (flockfile) */
} FILE;
extern FILE *stdin, *stdout, *stderr;
FILE *fopen(char *path, char *mode);
FILE *fdopen(int fd, char *mode);
FILE *freopen(char *path, char *mode, FILE *f);
int fclose(FILE *f);
int fflush(FILE *f);
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
int setvbuf(FILE *f, char *buf, int mode, size_t size);
void setbuf(FILE *f, char *buf);
void setlinebuf(FILE *f);
int fgetc(FILE *f);
int getc(FILE *f);
int getchar(void);
/* a buffer unit as getc returns it: the unsigned char's value on a
 * byte machine, where a signed char would sign-extend a byte above
 * 127 (and a 255 byte would read as EOF); the code point as it is on
 * trivm, whose char holds one */
#if UCHAR_MAX == 255
#define __stdio_unit(c) ((int)(unsigned char)(c))
#else
#define __stdio_unit(c) (c)
#endif
/* getc and putc take the buffer directly while it has data or room
 * (the functions above and below do the rest) */
#define getc(f) ((f)->rcnt > 0 ? ((f)->rcnt--, __stdio_unit((f)->buf[(f)->pos++])) : fgetc(f))
#define getchar() getc(stdin)
int ungetc(int c, FILE *f);
char *fgets(char *s, int n, FILE *f);
int fputc(int c, FILE *f);
int putc(int c, FILE *f);
int putchar(int c);
#define putc(c, f) ((f)->wcnt > 0 ? ((f)->wcnt--, (f)->buf[(f)->n++] = (char)(c)) : fputc((c), (f)))
#define putchar(c) putc((c), stdout)
int fputs(char *s, FILE *f);
int puts(char *s);
size_t fread(void *p, size_t size, size_t n, FILE *f);
size_t fwrite(void *p, size_t size, size_t n, FILE *f);
int fseek(FILE *f, long off, int whence);
long ftell(FILE *f);
typedef long fpos_t;
int fgetpos(FILE *f, fpos_t *pos);
int fsetpos(FILE *f, const fpos_t *pos);
#define fseeko(f, off, whence) fseek(f, (long)(off), whence)   /* off_t is a long */
#define ftello(f) ((long)ftell(f))
/* each stream has a recursive lock of its own, which every call holds
 * (POSIX flockfile): a thread waiting for input on one stream does not
 * stop output on another; the _unlocked calls leave it to the caller */
void flockfile(FILE *f);
int ftrylockfile(FILE *f);
void funlockfile(FILE *f);
int getc_unlocked(FILE *f);
int getchar_unlocked(void);
int putc_unlocked(int c, FILE *f);
int putchar_unlocked(int c);
void rewind(FILE *f);
int feof(FILE *f);
int ferror(FILE *f);
void clearerr(FILE *f);
int fileno(FILE *f);
int printf(char *fmt, ...);
int fprintf(FILE *f, char *fmt, ...);
int sprintf(char *s, char *fmt, ...);
int snprintf(char *s, size_t n, char *fmt, ...);
int vprintf(char *fmt, va_list ap);
int vfprintf(FILE *f, char *fmt, va_list ap);
int vsprintf(char *s, char *fmt, va_list ap);
int vsnprintf(char *s, size_t n, char *fmt, va_list ap);
int vasprintf(char **out, const char *fmt, va_list ap);
int asprintf(char **out, const char *fmt, ...);
int sscanf(const char *s, const char *fmt, ...);
int fscanf(FILE *f, const char *fmt, ...);
int scanf(const char *fmt, ...);
int vsscanf(const char *s, const char *fmt, va_list ap);
int vfscanf(FILE *f, const char *fmt, va_list ap);
void perror(char *s);
int remove(char *path);
int renameat(int ofd, char *old, int nfd, char *new_);
int rename(char *old, char *new_);
int dprintf(int fd, char *fmt, ...);
int vdprintf(int fd, char *fmt, va_list ap);
char *ctermid(char *s);
FILE *fmemopen(void *buf, size_t size, char *mode);
long getline(char **line, size_t *cap, FILE *f);
long getdelim(char **line, size_t *cap, int delim, FILE *f);
FILE *popen(const char *cmd, const char *mode);
int pclose(FILE *f);
char *tmpnam(char *s);
FILE *tmpfile(void);
#define L_tmpnam 64
#define FILENAME_MAX 256
#endif
