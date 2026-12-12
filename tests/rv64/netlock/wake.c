/* Hart 1 receives a packet between a readiness probe and sleep on
 * hart 0. No timer or later packet helps it. */
#include "../../../os/kernel/netlock.c"
#include "../../../os/kernel/netio.c"

int ncpu = 3;
long bkl_owner = 1;
static long hart, sleeping;
static struct netwait first, second;
static int wakes, inject;

long arch_hartid(void) { return hart; }
void panic(char *s) { __builtin_trap(); }
void bkl_not_held(char *s) { panic(s); }
void tlb_check(void) {}

long arch_cas(long *p, long old, long v)
{
    if (inject && p == &second.next && v) {
        /* Detach between reading the head and linking the next node. */
        inject = 0;
        hart = 0;
        net_drain();
        hart = 1;
    }
    long was = *p;
    if (was == old) *p = v;
    return was;
}

void wakeup(long chan)
{
    if (sleeping == chan) sleeping = 0;
    wakes++;
}

static void notify(int h, struct netwait *w)
{
    hart = h;
    net_read();
    net_take(&w->lock, NET_SOCKET);
    net_wake(w);
    net_drop(&w->lock);
    net_unlock();
    hart = 0;
}

/* The packet can also arrive after EAGAIN but before BKL reentry.
 * Drain its only notification upon reentry. The original recv must
 * then retry, even though the pending list is now empty. */
static struct socket stream;
static int attempts;
static struct proc reader;
struct proc *cur = &reader;
int restarted;

void sock_lock(struct socket *s) { net_take(&s->wait.lock, NET_SOCKET); }
void sock_unlock(struct socket *s) { net_drop(&s->wait.lock); }
void sleep_on(long chan) { panic("lost wakeup"); }
void sock_close_now(struct socket *s) { panic("close"); }
void net_flush(void) { panic("flush"); }
int lo_pending(void) { return 0; }
void send_sig_self(int sig) { panic("signal"); }
long clock_ms(void) { return 1; }
long va2pa(struct proc *p, long va, int write) { return -1; }
char *P2V(long pa) { return 0; }
void frame_ref(long f) { panic("ref"); }
void frame_unref(long f) { panic("unref"); }
void kmemcpy(void *d, void *s, long n) { panic("copy"); }
int copyin(struct proc *p, char *d, long va, long n) { return -1; }
int copyout(struct proc *p, long va, char *s, long n) { return -1; }

void net_begin_batch(struct unlocked *u) { bkl_owner = 0; }

void net_end_batch(struct unlocked *u)
{
    net_unlock();
    if (attempts == 1) {
        hart = 1;
        net_read();
        sock_lock(&stream);
        stream.events++;
        net_wake(&stream.wait);
        sock_unlock(&stream);
        net_unlock();
        hart = 0;
    }
    bkl_owner = 1;
    net_drain();
}

static long receive(struct socket *s, struct sockbuf *u, long n, long flags)
{
    if (++attempts > 2) panic("unexpected retry");
    return attempts == 1 ? -EAGAIN : 0;
}

int main(void)
{
    net_read();
    net_unlock();
    notify(1, &first);
    notify(2, &first);
    net_read();                     /* poll probes another descriptor */
    net_unlock();
    sleeping = (long)&first;
    net_drain();
    if (sleeping || wakes != 1) return 1;
    notify(1, &first);
    inject = 1;
    notify(1, &second);
    if (wakes != 2) return 2;
    notify(2, &first);
    net_drain();
    if (wakes != 4 || first.next || second.next) return 3;
    static struct sockops ops;
    ops.recv_user = receive;
    stream.ops = &ops;
    stream.family = AF_INET;
    stream.type = SOCK_STREAM;
    if (sock_recv(&stream, 0, 1, 0, 0, 0)) return 4;
    return wakes != 5 || attempts != 2 || stream.busy || stream.wait.next;
}
