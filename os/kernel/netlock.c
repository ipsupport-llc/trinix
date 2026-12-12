/* Network lock order and deferred notifications (docs/OS.md "SMP").
 * Interrupts are off. Only this hart touches its lock stack. */
#include "kernel.h"
#include "net.h"

struct netcpu {
    long reader, head;
    int mode, depth;
    long *locks[10];
    int ranks[10];
};
static struct netcpu cpu[NCPU];

static void take(long *p)
{
    long me = arch_hartid() + 1;
    long old;
    while ((old = arch_cas(p, 0, me))) {
        if (old == me) panic("recursive network lock");
        tlb_check();
    }
}

static void drop(long *p)
{
    long me = arch_hartid() + 1;
    if (arch_cas(p, me, 0) != me) panic("network lock owner");
}

int net_held(void)
{
    struct netcpu *c = &cpu[arch_hartid()];
    return c->mode || c->depth;
}

void net_check(char *where)
{
    if (!cpu[arch_hartid()].mode) panic(where);
}

/* Readers never contend with one another. Writers already have the
 * BKL, as does a reader on entry, so a writer cannot starve. */
void net_read(void)
{
    struct netcpu *c = &cpu[arch_hartid()];
    if (net_held()) panic("nested net_read");
    take(&c->reader);
    c->mode = 1;
}

void net_config(void)
{
    BKL_HELD("net_config");
    if (net_held()) panic("nested net_config");
    for (int i = 0; i < ncpu; i++) take(&cpu[i].reader);
    cpu[arch_hartid()].mode = 2;
}

void net_unlock(void)
{
    struct netcpu *c = &cpu[arch_hartid()];
    if (!c->mode || c->depth) panic("net_unlock");
    if (c->mode == 1) drop(&c->reader);
    else for (int i = ncpu - 1; i >= 0; i--) drop(&cpu[i].reader);
    c->mode = 0;
}

void net_take(long *p, int rank)
{
    struct netcpu *c = &cpu[arch_hartid()];
    int n = c->depth;
    if ((!c->mode && rank != NET_LEAF) || n >= 10 || (n && rank <= c->ranks[n-1]))
        panic("network lock order");
    take(p);
    c->ranks[n] = rank;
    c->locks[n] = p;
    c->depth++;
}

void net_drop(long *p)
{
    struct netcpu *c = &cpu[arch_hartid()];
    if (!c->depth || c->locks[--c->depth] != p) panic("network unlock order");
    drop(p);
}

void net_assert(long *p)
{
    if (arch_cas(p, 0, 0) != arch_hartid() + 1) panic("missing network lock");
}

long net_add(long *p, long delta)
{
    long v = arch_cas(p, 0, 0);
    for (;;) {
        long old = arch_cas(p, v, v + delta);
        if (old == v) return v + delta;
        v = old;
    }
}

/* One producer per head. A link is zero when idle, -1 at the tail.
 * The channel's own lock excludes other producers for that link.
 * The BKL consumer can detach the list between reading and pushing. */
void net_wake(struct netwait *w)
{
    long *head = &cpu[arch_hartid()].head;
    net_assert(&w->lock);
    long h = arch_cas(head, 0, 0);
    if (arch_cas(&w->next, 0, h ? h : -1)) return;
    if (arch_cas(head, h, (long)w) != h) {
        arch_cas(&w->next, h, -1);
        arch_cas(head, 0, (long)w);
    }
}

void net_drain(void)
{
    BKL_HELD("net_drain");
    if (net_held()) panic("drain under network lock");
    for (int i = 0; i < ncpu; i++) {
        long *head = &cpu[i].head;
        if (!*head) continue;             /* hint only, producer also drains */
        long h;
        do h = arch_cas(head, 0, 0); while (arch_cas(head, h, 0) != h);
        while (h && h != -1) {
            struct netwait *w = (struct netwait *)h;
            long next = arch_cas(&w->next, 0, 0);
            if (!next || arch_cas(&w->next, next, 0) != next) panic("netwait");
            wakeup(h);
            h = next;
        }
    }
}

void net_leave(void)
{
    net_unlock();
    net_drain();
}
