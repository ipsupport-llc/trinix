#ifndef HTTPD_H
#define HTTPD_H

#include "events.h"
#include <dirent.h>
#include <netinet/in.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <tbytes.h>

#define HEADMAX 16384
#define PIECE 8192

struct route {
    char *prefix, *addr;
    union {
        struct sockaddr_in in;
        struct sockaddr_un un;
    } sa;
    int family;
    socklen_t salen;
};

struct site {
    char *root, *index_name;
    int listing, nfcgi;
    struct route *routes;
};

struct app;
struct conn {
    struct conn *next;
    struct watch watch;
    int fd, file;
    int http11, keep, head, chunked, active, finished, dead;
    int scanning;
    char *file_type;
    long deadline, file_left;
    char peer_ip[16];
    int peer_port;
    char *log_request;
    char *in, *out;
    long in_len, in_cap, out_off, out_len, out_cap;
    DIR *listing;
    char *listing_url;
    FILE *encoded;
    struct tbstate tb;
    struct app *app;
};

extern struct site default_site;
extern int port, health_on;
extern unsigned fcgi_secs;
extern long keepalive_secs, max_connections, max_body;

int serve(int listener, int shared);
long now_ms(void);
int retry_io(void);
int stream_socket(int family);
void consume_input(struct conn *c, long n);
char *headerval(char *h, char *hend, char *name, long *len);
long decimal(char *s, long n);
struct site *request_site(char *headers, char *hend);
struct route *froute(struct site *site, char *path);

void read_request(struct conn *c, int ready);
void request_log(struct conn *c, int code);
void queue(struct conn *c, const char *data, long n);
void payload(struct conn *c, const char *buf, long n);
void finish_reply(struct conn *c);
void reply(struct conn *c, int code, char *what, char *type, long len, int encoded);
void error_reply(struct conn *c, int code, char *what);
void fail(struct conn *c, int code, char *what);

void static_start(struct conn *c, struct site *site, char *url);
int static_pending(struct conn *c);
void static_step(struct conn *c);
void static_close(struct conn *c);

void resolve_route(struct route *r);
void fcgi_start(struct conn *c, struct route *r, char *method, char *url, char *ver,
                char *headers, char *hend, long body);
int fcgi_client_interest(struct conn *c);
void fcgi_client_step(struct conn *c);
long fcgi_deadline(struct conn *c);
void fcgi_step(struct conn *c, long now);
void fcgi_close(struct conn *c);

#endif
