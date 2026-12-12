/* jail - make and remove jails (jail(8); FreeBSD's command, the parts
 * trinix has):
 *
 *   jail -c [-f conf] param=value ... [command=prog [arg ...]]
 *   jail -c [-f conf] [name ...]          from jail.conf (all: no names)
 *   jail -r [-f conf] name|jid|'*' ...
 *
 * Parameters: name, path, host.hostname, ip4 (inherit or disable),
 * persist (or nopersist), exec.start and exec.stop (sh command lines run
 * in the jail after it is made and before it is removed), command (the
 * rest of the arguments: a program to run in the jail, whose exit
 * status jail returns). A jail with no process to keep it (no command,
 * no exec.start) needs persist.
 *
 * jail.conf (default /etc/jail.conf) is FreeBSD's form: parameters at
 * the top apply to every jail, then a block a jail:
 *
 *   path = "/jails/$name";
 *   www {
 *       host.hostname = "www";
 *       exec.start = "service -A start";
 *       exec.stop = "service -A stop";
 *       persist;
 *   }
 *
 * Values are words or "strings"; $name and ${name} are the jail's
 * name; # and // start comments. */
#include <sys/jail.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NPAR 16
#define NJ 32
struct spec {
    char *name, *path, *host, *start, *stop;
    int ip4, persist;
    char **command;                     /* argv, or 0 */
};
struct block { char *name; char *key[NPAR], *val[NPAR]; int n; };

static struct block glob, blocks[NJ];
static int nblocks;
static char *conf = "/etc/jail.conf";

static void die(char *msg, char *what)
{
    fprintf(stderr, "jail: %s%s%s\n", what ? what : "", what ? ": " : "", msg);
    exit(1);
}

static int usage(void)
{
    fprintf(stderr, "usage: jail -c [-f conf] param=value ... [command=prog [arg ...]]\n"
                    "       jail -c [-f conf] [name ...]\n"
                    "       jail -r [-f conf] name|jid|'*' ...\n");
    return 2;
}

/* ---- jail.conf ---- */

static char *src;
static int line = 1;

static void skip(void)
{
    for (;;) {
        while (*src && isspace((unsigned char)*src)) { if (*src == '\n') line++; src++; }
        if (*src == '#' || (src[0] == '/' && src[1] == '/')) { while (*src && *src != '\n') src++; continue; }
        return;
    }
}

/* the next token: a word, a "string" (unquoted), or one of { } = ; */
static char *token(int *quoted)
{
    static char buf[1024];
    int n = 0;
    *quoted = 0;
    skip();
    if (!*src) return 0;
    if (strchr("{}=;", *src)) { buf[0] = *src++; buf[1] = 0; return buf; }
    if (*src == '"') {
        *quoted = 1;
        src++;
        while (*src && *src != '"' && n < 1023) {
            if (*src == '\\' && src[1]) src++;
            if (*src == '\n') line++;
            buf[n++] = *src++;
        }
        if (*src != '"') return 0;
        src++;
    } else
        while (*src && !isspace((unsigned char)*src) && !strchr("{}=;\"", *src) && n < 1023) buf[n++] = *src++;
    buf[n] = 0;
    return buf;
}

static void conf_error(char *msg)
{
    char where[300];
    snprintf(where, sizeof where, "%s, line %d", conf, line);
    die(msg, where);
}

static void add(struct block *b, char *k, char *v)
{
    if (b->n >= NPAR) conf_error("too many parameters");
    b->key[b->n] = strdup(k);
    b->val[b->n++] = strdup(v);
}

static void read_conf(int must)
{
    FILE *f = fopen(conf, "r");
    if (!f) {
        if (must) die(strerror(errno), conf);
        return;
    }
    static char text[16384];
    long n = (long)fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    src = text;
    struct block *cur = &glob;
    for (;;) {
        int q;
        char *t = token(&q);
        if (!t) break;
        if (!q && !strcmp(t, "}")) {
            if (cur == &glob) conf_error("} with no block");
            cur = &glob;
            continue;
        }
        char key[256];
        snprintf(key, sizeof key, "%s", t);
        t = token(&q);
        if (!t) conf_error("unexpected end");
        if (!q && !strcmp(t, "{")) {                 /* name { */
            if (cur != &glob) conf_error("a block inside a block");
            if (nblocks >= NJ) conf_error("too many jails");
            cur = &blocks[nblocks++];
            cur->name = strdup(key);
            continue;
        }
        if (!q && !strcmp(t, ";")) { add(cur, key, ""); continue; }   /* a flag: persist; */
        if (q || strcmp(t, "=")) conf_error("want = or ;");
        t = token(&q);
        if (!t) conf_error("a value is missing");
        char val[1024];
        snprintf(val, sizeof val, "%s", t);
        t = token(&q);
        if (!t || q || strcmp(t, ";")) conf_error("want ;");
        add(cur, key, val);
    }
    if (cur != &glob) conf_error("a block is not closed");
}

/* value with $name and ${name} replaced */
static char *subst(char *v, char *name)
{
    char out[1024];
    int n = 0;
    for (char *p = v; *p; ) {
        if (!strncmp(p, "${name}", 7) || (!strncmp(p, "$name", 5) && !isalnum((unsigned char)p[5]) && p[5] != '_')) {
            if (n + (int)strlen(name) >= (int)sizeof out) die("a value too long", name);
            strcpy(out + n, name);
            n += (int)strlen(name);
            p += p[1] == '{' ? 7 : 5;
        } else {
            if (n + 1 >= (int)sizeof out) die("a value too long", name);
            out[n++] = *p++;
        }
    }
    out[n] = 0;
    return strdup(out);
}

/* ---- parameters ---- */

static void set(struct spec *s, char *k, char *v)
{
    if (!strcmp(k, "name")) s->name = v;
    else if (!strcmp(k, "path")) s->path = v;
    else if (!strcmp(k, "host.hostname")) s->host = v;
    else if (!strcmp(k, "exec.start")) s->start = v;
    else if (!strcmp(k, "exec.stop")) s->stop = v;
    else if (!strcmp(k, "persist")) s->persist = !*v || !strcmp(v, "1") || !strcmp(v, "true");
    else if (!strcmp(k, "nopersist")) s->persist = 0;
    else if (!strcmp(k, "ip4")) {
        if (!strcmp(v, "inherit")) s->ip4 = JAIL_IP4_INHERIT;
        else if (!strcmp(v, "disable")) s->ip4 = JAIL_IP4_DISABLE;
        else die("ip4 is inherit or disable", v);
    } else die("no such parameter (name, path, host.hostname, ip4, persist, exec.start, exec.stop, command)", k);
}

/* the spec of jail name from jail.conf: the top's parameters, then its block's */
static int from_conf(char *name, struct spec *s)
{
    struct block *b = 0;
    for (int i = 0; i < nblocks; i++) if (!strcmp(blocks[i].name, name)) b = &blocks[i];
    if (!b) return 0;
    memset(s, 0, sizeof *s);
    s->name = name;
    for (int i = 0; i < glob.n; i++) set(s, glob.key[i], subst(glob.val[i], name));
    for (int i = 0; i < b->n; i++) set(s, b->key[i], subst(b->val[i], name));
    return 1;
}

/* a jail by name or jid: its jid, or 0 */
static int find(char *s)
{
    struct jailinfo ji;
    char *end;
    long n = strtol(s, &end, 10);
    if (*s && !*end) return jail_get((int)n, 0, &ji) > 0 ? (int)n : 0;
    for (int jid = 1; (jid = jail_get(jid, 1, &ji)) > 0; jid++)
        if (!strcmp(ji.name, s)) return jid;
    return 0;
}

/* every descriptor above 2: none of the host's goes into the jail */
static void close_others(void)
{
    struct rlimit rl;
    long max = getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_max > 0 && rl.rlim_max <= 65536 ? (long)rl.rlim_max : 65536;
    for (long fd = 3; fd < max; fd++) close((int)fd);
}

static int wait_for(int pid)
{
    int st;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return 1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

/* make the jail; with a command, run it there and return its status */
static int create(struct spec *s)
{
    if (!s->path) die("no path", s->name);
    if (!s->command && !s->start && !s->persist)
        die("no process would keep it: give persist, exec.start or command", s->name ? s->name : s->path);
    int pfd[2];
    if (pipe(pfd) < 0) die(strerror(errno), "pipe");
    int pid = fork();
    if (pid < 0) die(strerror(errno), "fork");
    if (pid == 0) {
        struct jail j = { s->path, s->name, s->host, s->ip4, s->persist };
        close(pfd[0]);
        int jid = jail(&j);
        int e = errno;
        write(pfd[1], &jid, sizeof jid);
        write(pfd[1], &e, sizeof e);
        close(pfd[1]);
        if (jid < 0) _exit(1);
        close_others();
        if (s->command) {
            execvp(s->command[0], s->command);
            fprintf(stderr, "jail: %s: %s\n", s->command[0], strerror(errno));
            _exit(127);
        }
        if (s->start) {
            execl("/bin/sh", "sh", "-c", s->start, (char *)0);
            _exit(127);
        }
        _exit(0);
    }
    close(pfd[1]);
    int jid = -1, e = 0;
    if (read(pfd[0], &jid, sizeof jid) != sizeof jid || read(pfd[0], &e, sizeof e) != sizeof e) jid = -1;
    close(pfd[0]);
    int st = wait_for(pid);
    if (jid < 0) {
        char *why = e == EEXIST ? "a jail of that name exists" : e == EPERM ? "only root on the host makes jails" : strerror(e);
        die(why, s->name ? s->name : s->path);
    }
    if (s->command) return st;
    struct jailinfo ji;
    jail_get(jid, 0, &ji);
    printf("%s: created\n", ji.name);
    if (s->start && st) fprintf(stderr, "jail: %s: exec.start exited %d\n", ji.name, st);
    return st ? 1 : 0;
}

static int remove_one(int jid, char *stop)
{
    struct jailinfo ji;
    if (jail_get(jid, 0, &ji) <= 0) return 1;
    if (stop) {
        int pid = fork();
        if (pid == 0) {
            close_others();
            if (jail_attach(jid) < 0) _exit(1);
            chdir("/");
            execl("/bin/sh", "sh", "-c", stop, (char *)0);
            _exit(127);
        }
        if (pid > 0) {
            int st = wait_for(pid);
            if (st) fprintf(stderr, "jail: %s: exec.stop exited %d\n", ji.name, st);
        }
    }
    if (jail_remove(jid) < 0) { fprintf(stderr, "jail: %s: %s\n", ji.name, strerror(errno)); return 1; }
    printf("%s: removed\n", ji.name);
    return 0;
}

int main(int argc, char **argv)
{
    int i = 1, mode = 0, explicit_conf = 0;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-c")) mode = 'c';
        else if (!strcmp(argv[i], "-r")) mode = 'r';
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) { conf = argv[++i]; explicit_conf = 1; }
        else return usage();
    }
    if (!mode) return usage();
    read_conf(explicit_conf);
    int params = i < argc && strchr(argv[i], '=') != 0;
    if (mode == 'c' && (params || (i < argc && !strcmp(argv[i], "persist")))) {
        struct spec s;
        memset(&s, 0, sizeof s);
        for (; i < argc; i++) {
            char *eq = strchr(argv[i], '=');
            if (eq && !strncmp(argv[i], "command=", 8)) {
                argv[i] += 8;
                s.command = argv + i;
                break;
            }
            if (!eq) { set(&s, argv[i], ""); continue; }
            *eq = 0;
            set(&s, argv[i], eq + 1);
        }
        return create(&s);                           /* parameters given: jail.conf is not asked */
    }
    int rc = 0;
    if (mode == 'c') {
        if (i >= argc) {                             /* every jail in jail.conf */
            if (!nblocks) die("no jails in it", conf);
            for (int k = 0; k < nblocks; k++) {
                struct spec s;
                from_conf(blocks[k].name, &s);
                rc |= create(&s);
            }
            return rc;
        }
        for (; i < argc; i++) {
            struct spec s;
            if (!from_conf(argv[i], &s)) { fprintf(stderr, "jail: %s: not in %s\n", argv[i], conf); rc = 1; continue; }
            rc |= create(&s);
        }
        return rc;
    }
    if (i >= argc) return usage();
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "*")) {
            struct jailinfo ji;
            int all[64], n = 0;
            for (int jid = 1; n < 64 && (jid = jail_get(jid, 1, &ji)) > 0; jid++) all[n++] = jid;
            for (int k = 0; k < n; k++) {
                struct spec s;
                jail_get(all[k], 0, &ji);
                rc |= remove_one(all[k], from_conf(ji.name, &s) ? s.stop : 0);
            }
            continue;
        }
        int jid = find(argv[i]);
        if (!jid) { fprintf(stderr, "jail: %s: no such jail\n", argv[i]); rc = 1; continue; }
        struct jailinfo ji;
        struct spec s;
        jail_get(jid, 0, &ji);
        rc |= remove_one(jid, from_conf(ji.name, &s) ? s.stop : 0);
    }
    return rc;
}
