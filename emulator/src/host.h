/* host.h - what the emulator needs from the host OS, in one place:
 * host/posix.c (macOS, Linux) or host/win32.c (Windows). Every other
 * file of the emulator includes this instead of system headers for
 * consoles, sockets, waiting and time.
 *
 * Waiting is one primitive: host_poll on "fds". On POSIX they are file
 * descriptors (stdin, pipes, sockets) and host_poll is poll(). On
 * Windows only sockets can be waited on together, so a wake pair is a
 * connected pair of loopback sockets, and the console is read by a
 * thread that writes what it reads into such a pair: host_con_fd()
 * is then that socket. */
#ifndef HOST_H
#define HOST_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00             /* Windows 10: WSAPoll, VT consoles */
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <io.h>
#define MSG_NOSIGNAL 0                  /* no SIGPIPE on Windows */
#ifndef SHUT_WR
#define SHUT_WR SD_SEND
#endif
typedef int host_socklen;
#else
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
typedef socklen_t host_socklen;
#endif

/* once, first thing in main: sockets, console code pages, binary stdio */
void host_init(void);
int host_take_power(void);              /* consume a host power-button event on hart 0 */
void host_rearm_power(void);            /* deliver it again after a guest reboot */

/* ---- time ---- */
double host_now_ms(void);               /* monotonic, ms, from an arbitrary origin */
double host_cpu_ms(void);               /* CPU time this process used, ms */

/* ---- console ---- */
int  host_in_tty(void);                 /* stdin is a terminal */
int  host_out_tty(void);                /* stdout is a terminal */
/* raw input: the guest echoes and edits; before_restore runs first when
 * the terminal is given back at normal exit */
void host_tty_raw(int vmin0, void (*before_restore)(void));
int  host_tty_is_raw(void);
void host_con_init(void);               /* input is read without blocking from now on */
/* host_con_init also takes the output's newline over: a terminal's own
 * LF -> CR LF is turned off (and given back at exit), so the guest can
 * move down a line without going to its start. host_out_cr says whether
 * the emulator must then write the CR of a guest newline itself (stdout
 * is a terminal); 0 for a pipe or a file, which get the newline as it is.
 * host_out_cooked gives the terminal its own LF -> CR LF back early, for
 * the emulator's last words (a crash report). */
int  host_out_cr(void);
void host_out_cooked(void);
int  host_con_fd(void);                 /* what host_poll waits on for input; -1: none */
/* up to n bytes of input: > 0 bytes, 0 at the end of input, -1 none now */
long host_con_read(void *buf, long n);
long host_con_read_wait(void *buf, long n);   /* the same, waiting for some */
int  host_term_size(int *rows, int *cols);    /* 1 if known */
void host_drain_out(void);              /* let the terminal take the last output */
void host_on_dump(void (*fn)(void));    /* a "where is every hart" request (SIGUSR1) */

/* ---- waiting ---- */
int  host_poll(struct pollfd *p, int n, int ms);   /* entries with fd < 0 are skipped */
int  host_pair(int fd[2]);              /* a non-blocking wake pair: 1 ok */
void host_pair_close(int fd[2]);
void host_ping(int fd);                 /* one byte into a pair's write end */
void host_drain(int fd);                /* empty a pair's read end */

/* ---- sockets (the network gateway) ---- */
int  sock_open(int type, int proto);    /* AF_INET; -1 on failure */
void sock_nonblock(int fd);             /* and no SIGPIPE, not inherited */
void sock_close(int fd);
int  sock_again(void);                  /* the last call would block (or was interrupted) */
int  sock_connecting(void);             /* a non-blocking connect is under way */
int  sock_accept(int fd);

/* ---- the host itself ---- */
int  host_entropy(void *buf, size_t n); /* 1 ok */
const char *host_desc(void);            /* "<cpu> (<os> <arch>)" */
int  host_dns(uint32_t *ip);            /* the first IPv4 resolver, host order: 1 ok */
int  host_rename(const char *from, const char *to);   /* replacing to */
int  host_fsync(FILE *f);               /* f's writes onto the host's disk (fsync, F_FULLFSYNC on macOS, FlushFileBuffers): 1 ok */

#endif
