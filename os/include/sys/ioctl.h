#ifndef _SYS_IOCTL_H
#define _SYS_IOCTL_H
/* ioctl numbers in the BSD encoding: direction, parameter length,
 * group and number (FreeBSD's sys/ioccom.h). */
#define IOCPARM_SHIFT 13
#define IOCPARM_MASK ((1 << IOCPARM_SHIFT) - 1)
#define IOCPARM_LEN(x) (((x) >> 16) & IOCPARM_MASK)
#define IOCBASECMD(x) ((x) & ~(IOCPARM_MASK << 16))
#define IOCGROUP(x) (((x) >> 8) & 0xff)
#define IOCNUM(x) ((x) & 0xff)
#define IOC_VOID 0x20000000UL
#define IOC_OUT  0x40000000UL
#define IOC_IN   0x80000000UL
#define IOC_INOUT (IOC_IN | IOC_OUT)
#define IOC_DIRMASK (IOC_VOID | IOC_OUT | IOC_IN)
#define _IOC(inout, group, num, len) ((unsigned long)((inout) | (((len) & IOCPARM_MASK) << 16) | ((group) << 8) | (num)))
#define _IO(g, n) _IOC(IOC_VOID, (g), (n), 0)
#define _IOWINT(g, n) _IOC(IOC_VOID, (g), (n), sizeof(int))
#define _IOR(g, n, t) _IOC(IOC_OUT, (g), (n), sizeof(t))
#define _IOW(g, n, t) _IOC(IOC_IN, (g), (n), sizeof(t))
#define _IOWR(g, n, t) _IOC(IOC_INOUT, (g), (n), sizeof(t))

#define TCGETS 0x5401
#define TCSETS 0x5402
#define TCSETSW 0x5403
#define TCSETSF 0x5404
#define TIOCSCTTY 0x540E
#define TIOCGPGRP 0x540F
#define TIOCSPGRP 0x5410
#define TIOCGWINSZ 0x5413
#define BLKRRPART 0x125f          /* a whole disk: read its partition table again (fdisk) */
#define TIOCSWINSZ 0x5414
#define FIONREAD 0x541B
#define TIOCNOTTY 0x5422
#define FIONBIO 0x5421
#define TIOCGPTN 0x80035430            /* the pty number of a master */
#define TIOCSCHARS 0x54C1              /* a pty master carries characters as they are (1), not UTF-8 bytes (0); trinix, trivm */
struct winsize { long ws_row, ws_col, ws_xpixel, ws_ypixel; };
int ioctl(int fd, long req, ...);
#endif
