/* pty.c - pseudo-terminals: /dev/ptyN (masters, major 6) and
 * /dev/pts/N (slaves, major 7), N = 0..NPTY-1, ttys[N + 1].
 *
 * Opening a master takes the pair (EBUSY while its master is open);
 * the slave can be opened while the master is. The slave is a terminal
 * like the console (tty.c), the master its other end:
 *
 *   - What the master writes is the terminal's input, through the line
 *     discipline (echo, ^C, canonical lines). What the slave writes
 *     (after OPOST/ONLCR) and echo are what the master reads.
 *   - Both sides use UTF-8 bytes on binary machines. On trivm, the
 *     slave uses trytes and the master uses bytes: the master
 *     reads the UTF-8 of each character and writes UTF-8 that becomes
 *     characters, in the byte view of <tbytes.h> (a tryte v >= 0 is the
 *     UTF-8 of U+v, v < 0 the 4-byte UTF-8 of U+10000-v; a byte that
 *     starts no valid sequence is a character of its own value). A
 *     sequence split across writes or reads is kept for the next one.
 *     TIOCSCHARS (1) on the master makes it carry characters as they
 *     are, as the slave does: for a terminal multiplexer such as screen,
 *     whose own terminal takes characters, not bytes (dropbear, whose
 *     other end is the network, keeps bytes).
 *   - Closing the master hangs the slave up: its reads return 0, its
 *     writes EIO, the session gets SIGHUP. Once every slave file is
 *     closed as well, the master reads 0.
 *
 * TIOCSWINSZ on either side sets the window size and sends SIGWINCH to
 * the foreground group; TCGETS/TCSETS on the master work on the slave's
 * modes, as on Linux (sshd sets the client's modes that way).
 */
#include "kernel.h"


static struct tty *ptyof(struct file *f) { return &ttys[f->tty]; }

long pty_open(struct file *f, long flags)
{
    long minor = f->ip->minor;
    if (minor < 0 || minor >= NPTY) return -ENXIO;
    struct tty *t = &ttys[minor + 1];
    f->tty = (int)minor + 1;
    if (f->ip->major == DEV_PTM) {
        if (t->used || t->slaves) return -EBUSY;   /* still in use from the last session */
        tty_setup(t);
        t->used = 1;
        t->jid = cur->jid;                         /* only its jail opens the slave */
        t->slaves = 0;
        t->slave_seen = 0;
        t->chars = 0;                              /* bytes until TIOCSCHARS */
        f->ptm = 1;
        return 0;
    }
    if (!t->used) return -EIO;
    if (cur->jid && t->jid != cur->jid) return -EPERM;   /* a terminal of the host or of another jail */
    t->slaves++;
    t->slave_seen = 1;
    return tty_open_ctty(t, flags);
}

void pty_close(struct file *f)
{
    struct tty *t = ptyof(f);
    if (f->ptm) {
        t->used = 0;
        tty_hangup(t);
        return;
    }
    if (--t->slaves == 0) wakeup((long)&t->otail);    /* the master reads 0 */
}

/* a character as UTF-8 bytes (the byte view of <tbytes.h>) */
static int encode(long t, int *b)
{
    long c = t < 0 ? 0x10000 - t : t;
    if (c < 0x80) { b[0] = (int)c; return 1; }
    if (c < 0x800) { b[0] = (int)(0xC0 + c / 64); b[1] = (int)(0x80 + c % 64); return 2; }
    if (c < 0x10000) {
        b[0] = (int)(0xE0 + c / 4096);
        b[1] = (int)(0x80 + c / 64 % 64);
        b[2] = (int)(0x80 + c % 64);
        return 3;
    }
    b[0] = (int)(0xF0 + c / 262144);
    b[1] = (int)(0x80 + c / 4096 % 64);
    b[2] = (int)(0x80 + c / 64 % 64);
    b[3] = (int)(0x80 + c % 64);
    return 4;
}

/* the sequence at b (n bytes): its length and *t; 0 when it may go on
 * past n; -1 when b[0] starts no valid sequence (as tbytes.c) */
static int decode(int *b, int n, long *t)
{
    int c = b[0], len;
    long v;
    if (c < 0x80) { *t = c; return 1; }
    if (c >= 0xC2 && c < 0xE0) { len = 2; v = c - 0xC0; }
    else if (c >= 0xE0 && c < 0xF0) { len = 3; v = c - 0xE0; }
    else if (c == 0xF0) { len = 4; v = 0; }
    else return -1;
    for (int i = 1; i < len; i++) {
        if (i >= n) return 0;
        if (b[i] < 0x80 || b[i] > 0xBF) return -1;
        v = v * 64 + b[i] - 0x80;
    }
    if (len == 3 && (v < 0x800 || v > 9841)) return -1;     /* overlong, or no tryte */
    if (len == 4) {
        if (v <= 0x10000 || v > 0x10000 + 9841) return -1;
        v = 0x10000 - v;
    }
    *t = v;
    return len;
}

/* the master reads: the slave's output as bytes */
long pty_read(struct file *f, long va, long n)
{
    struct tty *t = ptyof(f);
    char tmp[243];
    long k = 0;
    if (t->otail == t->ohead && t->noutb == 0) {
        if (t->slave_seen && t->slaves == 0) return 0;
        if (f->nonblock) return -EAGAIN;
        sleep_on((long)&t->otail);
        return 0;
    }
    /* as much as the reader asked for, in pieces of tmp: dropbear sends
     * what one read gives as one packet, and 243 bytes a read made ssh
     * output four times slower than the exec channel */
    long total = 0;
    for (;;) {
        k = 0;
        while (total + k < n && k < 243) {
            if (t->noutb == 0) {
                if (t->ohead == t->otail) break;
                long c = t->out[t->ohead % TTY_OUT];
                t->ohead++;
                if (TEXT_UTF8 || t->chars) { tmp[k++] = (char)c; continue; }
                t->noutb = encode(c, t->outb);
            }
            tmp[k++] = (char)t->outb[0];
            for (int i = 1; i < t->noutb; i++) t->outb[i - 1] = t->outb[i];
            t->noutb--;
        }
        if (k && copyout(cur, va + total, tmp, k) < 0) return total ? total : -EFAULT;
        total += k;
        if (k < 243 || total >= n) break;
    }
    wakeup((long)&t->ohead);
    return total;
}

/* the master writes: bytes that become the terminal's input */
long pty_write(struct file *f, long va, long n)
{
    struct tty *t = ptyof(f);
    char tmp[243];
    long done = 0;
    if (tty_room(t) <= 0) {
        if (f->nonblock) return -EAGAIN;
        sleep_on((long)&t->qhead);
        return 0;
    }
    while (done < n && tty_room(t) > 0) {
        long k = n - done < 243 ? n - done : 243;
        if (copyin(cur, tmp, va + done, k) < 0) return done ? done : -EFAULT;
        long i = 0;
        while (i < k && tty_room(t) > 0) {
            if (t->chars && !TEXT_UTF8) { tty_input(t, tmp[i++]); continue; }    /* TIOCSCHARS: a character */
            long b = tmp[i++] % 256;                    /* a byte, as sockets give them */
            if (b < 0) b += 256;
            if (TEXT_UTF8) { tty_input(t, (int)b); continue; }
            t->inb[t->ninb++] = (int)b;
            for (;;) {                                  /* take what is complete */
                long c;
                int len = decode(t->inb, t->ninb, &c);
                if (len == 0) break;                    /* wait for the rest */
                if (len < 0) { c = t->inb[0]; len = 1; }
                tty_input(t, (int)c);
                for (int j = len; j < t->ninb; j++) t->inb[j - len] = t->inb[j];
                t->ninb -= len;
                if (t->ninb == 0) break;
            }
        }
        done += i;
        if (i < k) break;
    }
    return done;
}

int pty_chans(struct file *f, long *c) { return tty_chans(ptyof(f), c); }

long pty_poll(struct file *f)
{
    struct tty *t = ptyof(f);
    long r = 0;
    int gone = t->slave_seen && t->slaves == 0;
    if (t->otail != t->ohead || t->noutb || gone) r += POLLIN;
    /* hang-up only once the output is read: dropbear closes the channel
     * on POLLHUP, and the end of what the program wrote (a whole ring of
     * it) was lost when it exited */
    if (gone && t->otail == t->ohead && t->noutb == 0) r += POLLHUP;
    if (tty_room(t) > 0) r += POLLOUT;
    return r;
}

#define TIOCGPTN 0x80035430
#define TIOCSCHARS 0x54C1                  /* <sys/ioctl.h>: trinix's own */

long pty_ioctl(struct file *f, long req, long va)
{
    struct tty *t = ptyof(f);
    if (req == TIOCSCHARS) {                      /* the master: characters (1) or bytes (0) */
        if (!f->ptm) return -ENOTTY;
        t->chars = va != 0;
        t->noutb = t->ninb = 0;
        return 0;
    }
    if (req == TIOCGPTN) {
        long n = f->tty - 1;
        return copyout(cur, va, (char *)&n, WORD) < 0 ? -EFAULT : 0;
    }
    if (req == 21518 || req == 21538 || req == 21520) return -ENOTTY;   /* TIOCSCTTY, TIOCNOTTY, TIOCSPGRP */
    return tty_ioctl(t, f, req, va);
}
