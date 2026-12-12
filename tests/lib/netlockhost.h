/* Single-hart stand-ins for the protocol tests. */
int ncpu = 1, rx_checks[NCPU], rx_changes[NCPU];
long arch_hartid(void) { return 0; }
long arch_cas(long *p, long old, long v)
{
    long r = *p;
    if (r == old) *p = v;
    return r;
}
long net_add(long *p, long n) { return *p += n; }
void net_take(long *p, int rank) { if (*p) abort(); *p = rank; }
void net_drop(long *p) { if (!*p) abort(); *p = 0; }
void sock_lock(struct socket *s) { net_take(&s->wait.lock, NET_SOCKET); }
void sock_unlock(struct socket *s) { net_drop(&s->wait.lock); }
