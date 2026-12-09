/* tyexc.c - Tryton's exceptions (os/include/tryton.h, docs/TRYTON.md):
 * the class hierarchy, the stack of handlers, raise, sys.argv and
 * sys.exit. A try in the generated C pushes a TyTry and calls setjmp
 * itself (trc then keeps that function's variables in memory, so they
 * survive the longjmp); ty_raise pops the top handler and longjmps to
 * it. With no handler left the program ends as CPython's does: the
 * last line of a traceback on stderr, exit status 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <tryton.h>

static volatile sig_atomic_t interrupted;
static int intr_on;                          /* ty_interrupts installed the handler */

static void interrupt(int sig)
{
    (void)sig;
    interrupted = 1;
}

void ty_check_interrupt(void)
{
    if (!interrupted) return;
    interrupted = 0;
    ty_fail("KeyboardInterrupt", "");
}

TyTry *ty_top;
TyExc *ty_cur;
TyList *ty_argv;

/* the builtin classes and their bases; os/bin/ty/exc.c has the same
 * table */
static char *builtin[] = {
    "BaseException", 0,
    "SystemExit", "BaseException",
    "KeyboardInterrupt", "BaseException",
    "Exception", "BaseException",
    "ArithmeticError", "Exception",
    "ZeroDivisionError", "ArithmeticError",
    "OverflowError", "ArithmeticError",
    "AssertionError", "Exception",
    "AttributeError", "Exception",
    "LookupError", "Exception",
    "IndexError", "LookupError",
    "KeyError", "LookupError",
    "NameError", "Exception",
    "UnboundLocalError", "NameError",
    "RuntimeError", "Exception",
    "NotImplementedError", "RuntimeError",
    "RecursionError", "RuntimeError",
    "TypeError", "Exception",
    "ValueError", "Exception",
    "UnicodeError", "ValueError",
    "UnicodeDecodeError", "UnicodeError",
    "UnicodeEncodeError", "UnicodeError",
    "MemoryError", "Exception",
    "EOFError", "Exception",
    "OSError", "Exception",
    "BlockingIOError", "OSError",
    "ChildProcessError", "OSError",
    "FileExistsError", "OSError",
    "FileNotFoundError", "OSError",
    "InterruptedError", "OSError",
    "IsADirectoryError", "OSError",
    "NotADirectoryError", "OSError",
    "PermissionError", "OSError",
    "ProcessLookupError", "OSError",
    "TimeoutError", "OSError",
    "ConnectionError", "OSError",
    "BrokenPipeError", "ConnectionError",
    "ConnectionAbortedError", "ConnectionError",
    "ConnectionRefusedError", "ConnectionError",
    "ConnectionResetError", "ConnectionError",
    "gaierror", "OSError",
    "herror", "OSError",
    "URLError", "OSError",
    "HTTPError", "URLError",
    "RemoteDisconnected", "ConnectionResetError",
    "UnsupportedOperation", "OSError",
    "SSLError", "OSError",
    "SSLCertVerificationError", "SSLError",
    "SSLZeroReturnError", "SSLError",
    "SSLEOFError", "SSLError",
    "SubprocessError", "Exception",
    "CalledProcessError", "SubprocessError",
    "JSONDecodeError", "ValueError",
    "Error", "Exception",                   /* sqlite3's (PEP 249) */
    "InterfaceError", "Error",
    "DatabaseError", "Error",
    "DataError", "DatabaseError",
    "OperationalError", "DatabaseError",
    "IntegrityError", "DatabaseError",
    "InternalError", "DatabaseError",
    "ProgrammingError", "DatabaseError",
    "NotSupportedError", "DatabaseError",
    "error", "Exception",                   /* zlib's */
    0
};

/* classes with a second base (CPython's multiple inheritance) */
static char *second[] = {
    "UnsupportedOperation", "ValueError",
    "SSLCertVerificationError", "ValueError",
    0
};

/* plain malloc: names are the program's literals, never collected */
typedef struct Cls { char *name, *base; struct Cls *next; } Cls;
static Cls *classes;
static char *cat3(char *a, char *b, char *c);

void ty_defclass(char *name, char *base)
{
    Cls *c = malloc(sizeof(Cls));
    if (!c) ty_fatal("MemoryError", "out of memory");
    c->name = name;
    c->base = base;
    c->next = classes;
    classes = c;
}

static char *basename_of(char *cls)
{
    for (Cls *c = classes; c; c = c->next) if (!strcmp(c->name, cls)) return c->base;
    for (int i = 0; builtin[i]; i += 2) if (!strcmp(builtin[i], cls)) return builtin[i + 1];
    return 0;
}

static long isa(char *c, char *cls)
{
    for (; c; c = basename_of(c)) {
        if (!strcmp(c, cls)) return 1;
        for (int i = 0; second[i]; i += 2)
            if (!strcmp(second[i], c) && isa(second[i + 1], cls)) return 1;
    }
    return 0;
}

long ty_isa(TyExc *e, char *cls) { return isa(e->cls, cls); }

char *ty_clsname(TyExc *e) { return e->cls; }

/* e.errno (which 0), e.code of an HTTPError (1), e.returncode of a
 * CalledProcessError (2) */
long ty_excode(TyExc *e, long which)
{
    if (which == 2) {
        if (!ty_isa(e, "CalledProcessError")) ty_fail("AttributeError", cat3("'", e->cls, "' object has no attribute 'returncode'"));
        return e->code;
    }
    if (which ? !ty_isa(e, "HTTPError") : !ty_isa(e, "OSError")) {
        char *m = ty_gcleaf(strlen(e->cls) + 40);
        strcpy(m, "'");
        strcat(m, e->cls);
        strcat(m, which ? "' object has no attribute 'code'" : "' object has no attribute 'errno'");
        ty_fail("AttributeError", m);
    }
    if (!e->code) ty_fatal("TypeError", "e.errno is None here: Tryton v1 cannot represent None");
    return e->code;
}

void ty_interrupts(void)
{
    struct sigaction old, act;
    memset(&act, 0, sizeof act);
    act.sa_handler = interrupt;
    sigemptyset(&act.sa_mask);
    if (!sigaction(SIGINT, NULL, &old) && old.sa_handler == SIG_DFL && !sigaction(SIGINT, &act, NULL)) {
        intr_on = 1;
        setvbuf(stdin, NULL, _IONBF, 0);     /* so poll() sees what input() has not read */
    }
}

/* before input() blocks on stdin: a Ctrl-C that came after the prompt
 * but before read() would set the flag and leave read() waiting; wait in
 * short polls that look at the flag instead */
void ty_wait_input(void)
{
    if (!intr_on) return;
    for (;;) {
        ty_check_interrupt();
        struct pollfd p = { 0, POLLIN, 0 };
        int r = poll(&p, 1, 100);
        if (r > 0 || (r < 0 && errno != EINTR)) return;   /* ready, at end or an error: read() says which */
    }
}

void ty_init(int argc, char **argv)
{
    ty_gcinit(argv);
    ty_argv = ty_lnew(argc);
    for (int i = 0; i < argc; i++) ty_lappend(ty_argv, (long)argv[i]);
}

void ty_push(TyTry *h)
{
    h->prev = ty_top;
    ty_top = h;
}

void ty_pop(TyTry *h) { ty_top = h->prev; }

void ty_fatal(char *kind, char *msg)
{
    fflush(stdout);
    fputs(kind, stderr);
    if (*msg) {
        fputs(": ", stderr);
        fputs(msg, stderr);
    }
    fputs("\n", stderr);
    exit(1);
}

void ty_raise(TyExc *e)
{
    TyTry *h = ty_top;
    if (!h) {
        if (ty_isa(e, "SystemExit")) {
            fflush(stdout);
            if (e->msg) { fputs(e->str, stderr); fputs("\n", stderr); }
            exit((int)e->code);
        }
        ty_fatal(e->cls, e->str);
    }
    ty_top = h->prev;
    ty_cur = e;
    longjmp(h->jb, 1);
}

TyExc *ty_exnew(char *cls, char *str, char *args)
{
    TyExc *e = ty_gcalloc(sizeof(TyExc));
    e->cls = cls;
    e->str = str;
    e->args = args;
    e->repr = 0;
    e->code = e->msg = e->vcode = 0;
    e->vmsg = e->strerror = e->filename = 0;
    return e;
}

/* cls(v); str() of a KeyError is the repr of its key, as in CPython */
TyExc *ty_exarg(char *cls, long v, char *tc)
{
    char *r = ty_repr(v, tc);
    return ty_exnew(cls, isa(cls, "KeyError") ? r : ty_str(v, tc), r);
}

void ty_fail(char *kind, char *msg) { ty_raise(ty_exarg(kind, (long)msg, "s")); }

static char *cat3(char *a, char *b, char *c)
{
    char *m = ty_gcleaf(strlen(a) + strlen(b) + strlen(c) + 1);
    strcpy(m, a);
    strcat(m, b);
    strcat(m, c);
    return m;
}

static char *oscls(long err);

/* OSError(errno, text[, path]); OSError itself becomes the subclass
 * for the errno, as in Python */
TyExc *ty_exos(char *cls, long err, char *text, char *path)
{
    if (!strcmp(cls, "OSError")) cls = oscls(err);
    char *n = ty_str(err, "i");
    char *str = cat3("[Errno ", n, "] ");
    str = cat3(str, text, "");
    char *args = cat3(n, ", ", ty_repr((long)text, "s"));
    if (path) {
        str = cat3(str, ": ", ty_repr((long)path, "s"));
    }
    TyExc *e = ty_exnew(cls, str, args);
    e->code = err;
    e->strerror = text;
    e->filename = path;
    return e;
}

TyExc *ty_oserror2(long err, char *a, char *b)
{
    TyExc *e = ty_oserror(err, a);
    e->str = cat3(e->str, " -> ", ty_repr((long)b, "s"));
    return e;
}

char *ty_exattr(TyExc *e, long which)
{
    char *v = which ? e->filename : e->strerror;
    if (!ty_isa(e, "OSError")) {
        char *m = cat3("'", e->cls, which ? "' object has no attribute 'filename'" : "' object has no attribute 'strerror'");
        ty_fail("AttributeError", m);
    }
    if (!v) ty_fatal("TypeError", which ? "e.filename is None here: Tryton v1 cannot represent None" :
                                          "e.strerror is None here: Tryton v1 cannot represent None");
    return v;
}

/* the subclass of OSError that Python picks for an errno */
static char *oscls(long err)
{
    switch (err) {
    case EAGAIN: return "BlockingIOError";
    case ECHILD: return "ChildProcessError";
    case EEXIST: return "FileExistsError";
    case ENOENT: return "FileNotFoundError";
    case EINTR: return "InterruptedError";
    case EISDIR: return "IsADirectoryError";
    case ENOTDIR: return "NotADirectoryError";
    case EACCES: case EPERM: return "PermissionError";
    case ESRCH: return "ProcessLookupError";
    case ETIMEDOUT: return "TimeoutError";
    case EPIPE: return "BrokenPipeError";
    case ECONNABORTED: return "ConnectionAbortedError";
    case ECONNREFUSED: return "ConnectionRefusedError";
    case ECONNRESET: return "ConnectionResetError";
    }
    return "OSError";
}

TyExc *ty_oserror(long err, char *path)
{
    if (err == EINTR) ty_check_interrupt();
    return ty_exos(oscls(err), err, strerror((int)err), path);
}

TyExc *ty_exitcode(long code)
{
    TyExc *e = ty_exarg("SystemExit", code, "i");
    e->code = code;
    return e;
}

TyExc *ty_exitmsg(char *msg)
{
    TyExc *e = ty_exarg("SystemExit", (long)msg, "s");
    e->code = 1;
    e->msg = 1;
    return e;
}

long ty_exit(TyExc *e)
{
    ty_raise(e);
    return 0;
}

/* e.verify_code, e.verify_message of an SSLCertVerificationError */
static void needverify(TyExc *e, char *attr)
{
    if (ty_isa(e, "SSLCertVerificationError") && e->vmsg) return;
    char *m = cat3("'", e->cls, "' object has no attribute '");
    ty_fail("AttributeError", cat3(m, attr, "'"));
}

long ty_ssl_vcode(TyExc *e) { needverify(e, "verify_code"); return e->vcode; }
char *ty_ssl_vmsg(TyExc *e) { needverify(e, "verify_message"); return e->vmsg; }
