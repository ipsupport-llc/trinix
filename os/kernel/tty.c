/* tty.c - terminals: the line discipline, the console, sessions.
 *
 * ttys[0] is the console (the CON_IN/CON_OUT registers); ttys[1..NPTY]
 * are the pseudo-terminals of pty.c; ttys[NPTY + 1..] the terminals on a
 * screen (vt.c, /dev/ttyvN), whose output goes to the emulator and whose
 * input a keyboard pushes in. Every one has the same line
 * discipline: in canonical mode (ICANON) characters are edited in a
 * line buffer with echo and a finished line moves to the read queue;
 * ^D ends input, ^U kills the line, ^W a word. Raw mode puts characters
 * straight in the queue; reads follow VMIN/VTIME. With ISIG, ^C and ^\
 * signal the foreground process group. Flags are Linux termios values
 * (layout in <termios.h>). A pty's output goes through OPOST/ONLCR into
 * a ring the master reads; the console writes characters as they are,
 * and the machine turns a newline into CR LF for the host's terminal
 * while OPOST and ONLCR are on (CON_MODE, docs/ISA.md): with ONLCR off a
 * newline only moves down a line, which screen's cursor motion needs.
 *
 * Sessions: setsid() (sysproc.c) leaves the controlling terminal; a
 * session leader that opens a pty slave (without O_NOCTTY) or uses
 * TIOCSCTTY gets it as its controlling terminal, which /dev/tty then
 * means. Every process starts on the console (ctty 0, session 0).
 *
 * Job control (POSIX 11.1.4): ^Z (VSUSP) sends SIGTSTP to the
 * foreground group; a background group that reads its terminal gets
 * SIGTTIN, one that writes with TOSTOP, sets the modes or the
 * foreground group gets SIGTTOU (tty_bg).
 */
#include "kernel.h"

#ifndef arch_kbd_ioctl
#define arch_kbd_ioctl(req, va) ((void)(req), (void)(va), -ENOTTY)   /* no USB keyboards */
#endif

struct tty ttys[NPTY + 1 + NVT];

/* the screen terminal t is, or -1 */
static int vt_of(struct tty *t)
{
    long i = t - ttys - (NPTY + 1);
    return i >= 0 && i < NVT ? (int)i : -1;
}

/* written straight through, without a ring: the console and a screen */
static int direct(struct tty *t) { return t == &ttys[0] || vt_of(t) >= 0; }

/* termios bits (binary, as in Linux) */
#define T_ISIG   1
#define T_ICANON 2
#define T_ECHO   8
#define T_ICRNL  256
#define T_TOSTOP 256                  /* in lflag */
#define T_OPOST  1
#define T_ONLCR  4
#define VMIN_I   6
#define VTIME_I  5

static int bit(long flags, long b) { return (flags / b) % 2 != 0; }

static void apply(struct tty *t)
{
    t->isig = bit(t->tio.lflag, T_ISIG);
    t->icanon = bit(t->tio.lflag, T_ICANON);
    t->echo = bit(t->tio.lflag, T_ECHO);
    t->icrnl = bit(t->tio.iflag, T_ICRNL);
    t->opost = bit(t->tio.oflag, T_OPOST);
    t->onlcr = bit(t->tio.oflag, T_ONLCR);
    if (t == &ttys[0]) arch_cons_onlcr(t->opost && t->onlcr);   /* the machine adds the console's CR */
}

/* a terminal as it starts: cooked, echoing, ^C interrupts */
void tty_setup(struct tty *t)
{
    kmemset((char *)&t->tio, 0, sizeof t->tio);
    t->tio.iflag = T_ICRNL;
    t->tio.oflag = T_OPOST + T_ONLCR;
    t->tio.cflag = 48;                /* CS8 */
    t->tio.lflag = T_ISIG + T_ICANON + T_ECHO + 16 + 32 + 32768;
    t->tio.cc[0] = 3;                 /* VINTR ^C */
    t->tio.cc[1] = 28;                /* VQUIT ^\ */
    t->tio.cc[2] = 127;               /* VERASE */
    t->tio.cc[3] = 21;                /* VKILL ^U */
    t->tio.cc[4] = 4;                 /* VEOF ^D */
    t->tio.cc[8] = 17;                /* VSTART ^Q */
    t->tio.cc[9] = 19;                /* VSTOP ^S */
    t->tio.cc[10] = 26;               /* VSUSP ^Z */
    t->tio.cc[14] = 23;               /* VWERASE ^W */
    t->tio.cc[VMIN_I] = 1;
    t->llen = 0;
    t->qhead = t->qtail = 0;
    t->ohead = t->otail = 0;
    t->eofs = 0;
    t->hup = 0;
    t->fg = 0;
    t->sid = 0;
    t->ninb = t->noutb = 0;
    t->ws[0] = 24;
    t->ws[1] = 80;
    t->ws[2] = t->ws[3] = 0;
    apply(t);
}

void tty_init(void)
{
    for (int i = 0; i <= NPTY + NVT; i++) tty_setup(&ttys[i]);
}

/* one character out: the console's register, or the pty's ring for the
 * master (dropped when the ring is full, as echo may be) */
static void putout(struct tty *t, int c)
{
    if (t == &ttys[0]) { kputc(c); return; }
    if (vt_of(t) >= 0) { vt_output(vt_of(t), c); return; }
    if (t->otail - t->ohead >= TTY_OUT) return;
    int was_empty = t->otail == t->ohead;
    t->out[t->otail % TTY_OUT] = (char)c;
    t->otail++;
    if (was_empty) wakeup((long)&t->otail);   /* a reader sleeps only on an empty ring */
}

static void output(struct tty *t, int c)
{
    if (t != &ttys[0] && c == '\n' && t->opost && t->onlcr) putout(t, '\r');
    putout(t, c);
}

static void echo(struct tty *t, int c)
{
    if (!t->echo) return;
    if (c == '\n' || c == '\r') { output(t, c); return; }
    if (c >= 0 && c < 32 && c != '\t' && c != 27) { output(t, '^'); output(t, c + 64); return; }
    output(t, c);
}

static void rubout(struct tty *t)
{
    if (t->echo) { output(t, 8); output(t, ' '); output(t, 8); }
}

/* take the line's last character off, and off the screen: on a machine
 * whose text is UTF-8 (machine.h TEXT_UTF8, as Linux's IUTF8) that is a
 * lead byte and its continuation bytes, one column */
static void erase_char(struct tty *t)
{
    if (t->llen <= 0) return;
    do t->llen--;
    while (TEXT_UTF8 && t->llen > 0 && (t->line[t->llen] & 0xC0) == 0x80);
    rubout(t);
}

static void enqueue(struct tty *t, int c)
{
    if (t->qtail - t->qhead < TTY_Q) { t->q[t->qtail % TTY_Q] = (char)c; t->qtail++; }
}

static void queue_line(struct tty *t)
{
    for (long i = 0; i < t->llen; i++) enqueue(t, t->line[i]);
    t->llen = 0;
    wakeup((long)t->q);
}

/* room for input: what a pty master may write before it waits */
long tty_room(struct tty *t)
{
    return TTY_Q - 1 - (t->qtail - t->qhead) - t->llen;
}

/* the console's size lives in the machine, not in t->ws; when it
 * changes the foreground group hears SIGWINCH, as a pty's group does
 * after TIOCSWINSZ (the console itself refuses TIOCSWINSZ) */
void tty_cons_resize(void)
{
    struct tty *t = &ttys[0];
    long r = arch_cons_rows(), c = arch_cons_cols();

    if (r != t->ws[0] || c != t->ws[1]) {
        t->ws[0] = r;
        t->ws[1] = c;
        tty_signal(t->fg, SIGWINCH);
    }
}

/* signals from the terminal go to the whole group, whoever typed */
void tty_signal(int pgid, int sig)
{
    if (pgid <= 1) return;
    for (int i = 0; i < nprocs; i++) {
        struct proc *p = &PROC_AT(i);
        if (p->state != P_UNUSED && p->state != P_ZOMBIE && p->pgid == pgid && p->pid != 1)
            send_sig(p, sig);
    }
}

/* one character of input through the line discipline */
void tty_input(struct tty *t, int c)
{
    if (c == '\r' && t->icrnl) c = '\n';
    /* the special characters come from c_cc; 0 disables one */
    long *cc = t->tio.cc;
    if (t->isig && c && (c == cc[0] || c == cc[1] || c == cc[10])) {
        echo(t, c);
        if (t->echo) output(t, '\n');
        t->llen = 0;
        tty_signal(t->fg, c == cc[0] ? SIGINT : c == cc[1] ? SIGQUIT : SIGTSTP);
        return;
    }
    if (!t->icanon) {
        echo(t, c);
        enqueue(t, c);
        wakeup((long)t->q);
        return;
    }
    if (c && c == cc[4]) {            /* VEOF */
        queue_line(t);
        t->eofs++;
        return;
    }
    if (c && c == cc[3]) {            /* VKILL */
        while (t->llen > 0) erase_char(t);
        return;
    }
    if (c && c == cc[14]) {           /* VWERASE */
        while (t->llen > 0 && t->line[t->llen - 1] == ' ') erase_char(t);
        while (t->llen > 0 && t->line[t->llen - 1] != ' ') erase_char(t);
        return;
    }
    if ((c && c == cc[2]) || c == 8 || c == 127) {
        erase_char(t);
        return;
    }
    if (c == '\n') {
        if (t->llen < TTY_LINE) t->line[t->llen++] = '\n';
        echo(t, '\n');
        queue_line(t);
        return;
    }
    if (t->llen < TTY_LINE - 1) { t->line[t->llen++] = (char)c; echo(t, c); }
}

/* The console pulls input only as it is needed: canonical mode stops
 * after a line, raw mode once `want` characters are queued. Type-ahead
 * stays in the console's receive queue until read or handled by the
 * current line discipline. This preserves line boundaries when the
 * editor switches modes and leaves unread lines for the next command. */
static void console_fill(long want)
{
    struct tty *t = &ttys[0];
    for (;;) {
        if (t->icanon && (t->qhead != t->qtail || t->eofs)) return;
        if (!t->icanon && (t->qtail - t->qhead >= want || t->qtail - t->qhead >= TTY_Q - 1)) return;
        long c = arch_cons_getc();
        if (c == 0) return;
        if (c < 0) {
            if (!t->hup) { t->hup = 1; queue_line(t); }
            return;
        }
        tty_input(t, (int)c);
    }
}

void tty_intr(void) { console_fill(1); }

/* A call on t from a background process group (job control), only
 * where t is the caller's controlling terminal and the caller's group is
 * above 1 (not init's). A foreground group with no members lets an
 * orphaned group through (a new login on the console after a shell has
 * left: nobody would give it the terminal), not one whose shell lives:
 * that shell takes the terminal back from its ended job a moment later.
 * Returns 1: go on; 0: the caller's group got sig and stopped, the call
 * starts again when it continues; -EINTR: sig has a handler; -EIO:
 * SIGTTIN ignored or blocked, or the group is orphaned (SIGTTOU ignored
 * or blocked: 1). */
static long tty_bg(struct tty *t, int sig)
{
    if (cur->ctty != t - ttys || cur->pgid <= 1 || t->fg <= 1 || cur->pgid == t->fg) return 1;
    int orphan = pgrp_orphaned(cur->pgid);
    if (orphan && !pgrp_live(t->fg, -1)) return 1;
    long h = cur->tg->sighand[sig];
    if (h == SIG_IGN_K || cur->sigmask[sig]) return sig == SIGTTOU ? 1 : -EIO;
    if (orphan) return -EIO;
    tty_signal(cur->pgid, sig);
    if (h != SIG_DFL_K) return -EINTR;
    call_again();
    return 0;
}

long tty_read(struct tty *t, struct file *f, long va, long n)
{
    long bg = tty_bg(t, SIGTTIN);
    if (bg <= 0) return bg;
    if (t == &ttys[0]) {
        if (!t->icanon) console_fill(n);
        if (t->qhead == t->qtail) console_fill(1);
    }
    if (t->qhead == t->qtail) {
        if (t->icanon && t->eofs > 0) { t->eofs--; return 0; }
        if (t->hup) return 0;
        long vmin = t->tio.cc[VMIN_I], vtime = t->tio.cc[VTIME_I];
        if (!t->icanon && vmin == 0 && vtime == 0) return 0;     /* poll */
        if (f->nonblock) return -EAGAIN;
        if (!t->icanon && vtime > 0 && vmin == 0) {
            if (restarted && cur->timedout) { cur->timedout = 0; return 0; }
            if (!cur->wake) cur->wake = clock_ms() + vtime * 100;
        }
        sleep_on((long)t->q);
        return 0;
    }
    cur->wake = 0;
    cur->timedout = 0;
    char tmp[243];
    long k = 0;
    while (k < n && t->qhead < t->qtail) {
        long m = 0;
        int nl = 0;
        while (m < 243 && k + m < n && t->qhead < t->qtail && !nl) {
            char c = t->q[t->qhead % TTY_Q];
            tmp[m++] = c;
            t->qhead++;
            nl = c == '\n' && t->icanon;
        }
        if (copyout(cur, va + k, tmp, m) < 0) return k ? k : -EFAULT;
        k += m;
        if (nl) break;
    }
    if (t != &ttys[0]) wakeup((long)&t->qhead);      /* room for the master */
    return k;
}

long tty_write(struct tty *t, struct file *f, long va, long n)
{
    char tmp[243];
    long done = 0;
    long bg = bit(t->tio.lflag, T_TOSTOP) ? tty_bg(t, SIGTTOU) : 1;
    if (bg <= 0) return bg;
    if (!direct(t)) {
        if (t->hup) return -EIO;
        long room = (TTY_OUT - (t->otail - t->ohead)) / 2;   /* ONLCR may double a character */
        if (room == 0) {
            if (f->nonblock) return -EAGAIN;
            sleep_on((long)&t->ohead);
            return 0;
        }
        if (n > room) n = room;
    }
    while (done < n) {
        long k = n - done < 243 ? n - done : 243;
        if (copyin(cur, tmp, va + done, k) < 0) return done ? done : -EFAULT;
        for (long i = 0; i < k; i++) output(t, tmp[i]);
        done += k;
    }
    if (vt_of(t) >= 0) vt_sync(vt_of(t));       /* the cursor, once a write */
    return done;
}

/* the channels a terminal is woken on (poll's wait); -1 for the
 * console, whose input poll itself reads from the machine */
int tty_chans(struct tty *t, long *c)
{
    if (t == &ttys[0]) return -1;
    c[0] = (long)t->q;
    c[1] = (long)&t->qhead;
    c[2] = (long)&t->otail;
    c[3] = (long)&t->ohead;
    return 4;
}

/* POLLIN / POLLOUT / POLLHUP of the terminal side */
long tty_poll(struct tty *t)
{
    long r = 0;
    if (t == &ttys[0] && t->qhead == t->qtail) console_fill(1);
    if (t->qhead != t->qtail || t->eofs || t->hup) r += POLLIN;
    if (direct(t) || TTY_OUT - (t->otail - t->ohead) >= 2) r += POLLOUT;
    if (!direct(t) && t->hup) r += POLLHUP;
    return r;
}

/* the master went away: no more input, and the session hears SIGHUP */
void tty_hangup(struct tty *t)
{
    int idx = (int)(t - ttys);
    t->hup = 1;
    if (t->fg > 1) { tty_signal(t->fg, SIGHUP); tty_signal(t->fg, SIGCONT); }
    for (int i = 0; i < nprocs; i++) {
        struct proc *p = &PROC_AT(i);
        if (p->state == P_UNUSED || p->ctty != idx) continue;
        if (t->sid && p->pid == t->sid && p->state != P_ZOMBIE) send_sig(p, SIGHUP);
        p->ctty = -1;
    }
    t->fg = 0;
    t->sid = 0;
    wakeup((long)t->q);
    wakeup((long)&t->ohead);
}

/* a session leader exits: its terminal is free, the foreground hears
 * SIGHUP, the rest of the session has no controlling terminal */
void tty_exit(struct proc *p)
{
    if (p->sid != p->pid || p->ctty <= 0) return;
    struct tty *t = &ttys[p->ctty];
    if (t->sid == p->sid) {
        if (t->fg > 1 && t->fg != p->pgid) { tty_signal(t->fg, SIGHUP); tty_signal(t->fg, SIGCONT); }
        t->sid = 0;
        t->fg = 0;
    }
    for (int i = 0; i < nprocs; i++)
        if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).sid == p->sid) PROC_AT(i).ctty = -1;
}

/* make t the controlling terminal of the caller, a session leader */
static long set_ctty(struct tty *t)
{
    int idx = (int)(t - ttys);
    if (cur->sid != cur->pid) return -EPERM;
    if (cur->ctty == idx) return 0;
    if (cur->ctty >= 0) return -EPERM;
    if (t->sid && t->sid != cur->sid) {
        if (cur->uid != 0 || jailed()) return -EPERM;   /* root may steal it, as on Linux (not a jail's) */
        for (int i = 0; i < nprocs; i++)
            if (PROC_AT(i).state != P_UNUSED && PROC_AT(i).sid == t->sid) PROC_AT(i).ctty = -1;
    }
    t->sid = cur->sid;
    t->fg = cur->pgid;
    cur->ctty = idx;
    return 0;
}

/* opening a pty slave or a screen terminal: a session leader without a
 * terminal takes it */
long tty_open_ctty(struct tty *t, long flags)
{
    if (!(flags & 256) && cur->sid == cur->pid && cur->ctty < 0 && t->sid == 0)   /* O_NOCTTY */
        set_ctty(t);
    return 0;
}

#define TCGETS     21505
#define TCSETS     21506
#define TCSETSW    21507
#define TCSETSF    21508
#define TIOCSCTTY  21518
#define TIOCGPGRP  21519
#define TIOCSPGRP  21520
#define TIOCGWINSZ 21523
#define TIOCSWINSZ 21524
#define FIONREAD   21531
#define TIOCNOTTY  21538

/* tcsetpgrp: the caller's terminal, a group of its session */
static long set_fg(struct tty *t, long pgid)
{
    if (cur->ctty != t - ttys) return -ENOTTY;
    long bg = tty_bg(t, SIGTTOU);
    if (bg <= 0) return bg;
    if (pgid <= 0) return -EINVAL;
    if (!pgrp_live((int)pgid, cur->sid)) return -EPERM;
    t->fg = (int)pgid;
    return 0;
}

long tty_ioctl(struct tty *t, struct file *f, long req, long va)
{
    long ws[4];
    if (req == TCSETS || req == TCSETSW || req == TCSETSF) {
        long bg = tty_bg(t, SIGTTOU);
        if (bg <= 0) return bg;
    }
    switch (req) {
    case TCGETS:
        return copyout(cur, va, (char *)&t->tio, sizeof t->tio) < 0 ? -EFAULT : 0;
    case TCSETS: case TCSETSW: case TCSETSF: {
        struct ktermios k;
        if (copyin(cur, (char *)&k, va, sizeof k) < 0) return -EFAULT;
        t->tio = k;
        if (req == TCSETSF) { t->qhead = t->qtail; t->llen = 0; }
        if (!bit(t->tio.lflag, T_ICANON) && t->llen) {
            for (long i = 0; i < t->llen; i++) enqueue(t, t->line[i]);
            t->llen = 0;
            wakeup((long)t->q);
        }
        apply(t);
        return 0;
    }
    case TIOCGWINSZ:
        if (t == &ttys[0]) {
            ws[0] = arch_cons_rows();
            ws[1] = arch_cons_cols();
            ws[2] = ws[3] = 0;
        } else kmemcpy((char *)ws, (char *)t->ws, sizeof ws);
        return copyout(cur, va, (char *)ws, sizeof ws) < 0 ? -EFAULT : 0;
    case TIOCSWINSZ:
        if (direct(t)) return -EINVAL;         /* the machine's or the screen's size */
        if (copyin(cur, (char *)ws, va, sizeof ws) < 0) return -EFAULT;
        if (ws[0] != t->ws[0] || ws[1] != t->ws[1] || ws[2] != t->ws[2] || ws[3] != t->ws[3]) {
            kmemcpy((char *)t->ws, (char *)ws, sizeof ws);
            tty_signal(t->fg, SIGWINCH);
        }
        return 0;
    case TIOCSCTTY:
        if (t == &ttys[0]) return -EPERM;
        return set_ctty(t);
    case TIOCNOTTY:
        if (cur->ctty != t - ttys) return -ENOTTY;
        if (cur->sid == cur->pid) tty_exit(cur);
        cur->ctty = -1;
        return 0;
    case TIOCGPGRP:
        ws[0] = t->fg;
        return copyout(cur, va, (char *)ws, WORD) < 0 ? -EFAULT : 0;
    case TIOCSPGRP:
        if (copyin(cur, (char *)ws, va, WORD) < 0) return -EFAULT;
        return set_fg(t, ws[0]);
    case FIONREAD:
        ws[0] = t->qtail - t->qhead;
        return copyout(cur, va, (char *)ws, WORD) < 0 ? -EFAULT : 0;
    }
    if (t == &ttys[0] || vt_of(t) >= 0) {      /* the keyboards' layouts (kbdmap(8)) */
        long r = arch_kbd_ioctl(req, va);
        if (r != -ENOTTY) return r;
    }
    if (vt_of(t) >= 0) return vt_ioctl(vt_of(t), req, va);   /* switching, the font */
    return -EINVAL;
}

/* tcsetpgrp(fd, pgid): the foreground group of the caller's terminal */
long sys_tcsetpgrp(long pgid, long fd)
{
    struct file *f = fd_get(cur->tg, fd);
    struct tty *t = f ? file_tty(f) : 0;
    if (!f) return -EBADF;
    if (!t) return -ENOTTY;
    return set_fg(t, pgid);
}
