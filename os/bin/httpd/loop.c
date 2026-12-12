/* Drive each ready connection once per wait, with bounded I/O in each step. */
#include "httpd.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int stream_socket(int family)
{
#ifdef SOCK_NONBLOCK
    return socket(family, SOCK_STREAM | SOCK_NONBLOCK, 0);
#else
    int fd = socket(family, SOCK_STREAM, 0);
    if (fd >= 0 && fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }
    return fd;
#endif
}

int retry_io(void)
{
    return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}

void consume_input(struct conn *c, long n)
{
    c->in_len -= n;
    if (c->in_len) memmove(c->in, c->in + n, c->in_len);
    else {
        free(c->in);
        c->in = 0;
        c->in_cap = 0;
    }
}

static void close_conn(struct conn *c)
{
    static_close(c);
    fcgi_close(c);
    event_remove(&c->watch);
    close(c->fd);
    free(c->in);
    free(c->out);
    free(c->log_request);
    free(c);
}

static void accept_ready(int listener, int shared, struct conn **clients, long *count)
{
    for (int i = 0; i < 32; i++) {
        if (shared && *count >= max_connections) return;
        struct sockaddr_in peer;
        socklen_t len = sizeof peer;
        int fd = accept(listener, (struct sockaddr *)&peer, &len);
        if (fd < 0) return;
        if (*count >= max_connections || fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
            close(fd);
            continue;
        }
        struct conn *c = calloc(1, sizeof *c);
        if (!c || event_add(&c->watch, fd, EV_READ) < 0) {
            free(c);
            close(fd);
            continue;
        }
        c->fd = fd;
        c->file = -1;
        c->deadline = now_ms() + keepalive_secs * 1000;
        if (!inet_ntop(AF_INET, &peer.sin_addr, c->peer_ip, sizeof c->peer_ip))
            strcpy(c->peer_ip, "-");
        c->peer_port = ntohs(peer.sin_port);
        c->next = *clients;
        *clients = c;
        (*count)++;
    }
}

static void send_output(struct conn *c)
{
    long n = c->out_len - c->out_off;
    if (n > PIECE) n = PIECE;
    long k = write(c->fd, c->out + c->out_off, n);
    if (k > 0) {
        c->deadline = now_ms() + keepalive_secs * 1000;
        c->out_off += k;
        if (c->out_off == c->out_len) {
            c->out_off = c->out_len = 0;
            free(c->out);
            c->out = 0;
            c->out_cap = 0;
        }
    } else if (!k || !retry_io()) c->dead = 1;
}

static void advance(struct conn *c, long now)
{
    int ready = c->watch.ready;
    if ((ready & EV_END) && !(ready & (EV_READ | EV_WRITE))) {
        c->dead = 1;
        return;
    }
    if (now >= c->deadline && (!c->app || c->out_len)) {
        c->dead = 1;
        return;
    }
    if (!c->active && (ready & (EV_READ | EV_END)))
        read_request(c, 1);
    if (!c->dead && (ready & EV_WRITE)) {
        if (!c->out_len && static_pending(c)) static_step(c);
        if (c->out_len) send_output(c);
    }
    if (c->app && !c->dead && (ready & (EV_READ | EV_END)))
        fcgi_client_step(c);
    if (c->app && !c->dead)
        fcgi_step(c, now);
    if (c->dead) return;
    if (c->finished && !c->out_len) {
        if (!c->keep) { c->dead = 1; return; }
        c->http11 = c->active = c->finished = c->chunked = c->head = 0;
        c->deadline = now_ms() + keepalive_secs * 1000;
        free(c->log_request);
        c->log_request = 0;
        if (c->in_len) read_request(c, 0);
    }
    int interest = !c->active ? EV_READ : fcgi_client_interest(c);
    if (c->out_len || static_pending(c)) interest |= EV_WRITE;
    event_modify(&c->watch, interest);
}

static int wait_time(struct conn *clients)
{
    long now = now_ms(), delay = INT_MAX;
    for (struct conn *c = clients; c; c = c->next) {
        long due = c->app ? fcgi_deadline(c) : c->deadline;
        if (c->out_len && c->deadline < due) due = c->deadline;
        if (due - now < delay) delay = due - now;
    }
    if (!clients) return -1;
    return delay > 0 ? delay : 0;
}

int serve(int listener, int shared)
{
    struct watch listen_watch;
    struct conn *clients = 0;
    long count = 0;
    if (event_add(&listen_watch, listener, EV_READ) < 0) return 1;
    for (;;) {
        if (event_wait(wait_time(clients)) < 0) {
            if (errno == EINTR) continue;
            perror("httpd: event wait");
            return 1;
        }
        long now = now_ms();
        struct conn **link = &clients;
        while (*link) {
            struct conn *c = *link;
            if (c->watch.ready || c->app || now >= c->deadline) advance(c, now);
            if (c->dead) {
                *link = c->next;
                close_conn(c);
                count--;
            } else link = &c->next;
        }
        if (listen_watch.ready & EV_READ) accept_ready(listener, shared, &clients, &count);
        /* Leave the backlog to siblings while this worker is full. */
        if (shared) event_modify(&listen_watch, count < max_connections ? EV_READ : 0);
    }
}
