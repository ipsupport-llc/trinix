#ifndef _TRYTON_H
#define _TRYTON_H
/* tryton.h - the runtime of Tryton programs (os/lib/tyrt.c, in libc).
 * The C that ty generates includes this file and nothing else
 * (docs/TRYTON.md).
 *
 * Values are words: int and bool are long, str is a NUL-terminated
 * char * (one code point per tryte on trivm, UTF-8 on riscv64),
 * list[T] is a TyList * whose items
 * are words (pointers stored as long). Runtime functions that must know
 * the element type take a type code: "i" int, "b" bool, "s" str,
 * "L..." list of the type that follows ("LLi" is list[list[int]]),
 * "y" bytes, "(...)" a tuple of the types inside ("(si)" is
 * tuple[str, int]; a tuple is a TyList of fixed length), "x" an
 * exception, "o" an object compared by identity (a socket), "D" key
 * value a dict ("DsLi" is dict[str, list[int]]), "S" key a set, and
 * "K", "V", "I" followed by a dict's code its keys(), values() and
 * items() views (a view is the TyDict itself).
 * A tnn Model is a TyModel * (struct tnn_model). Memory is collected
 * (os/lib/tygc.c, docs/TRYTON.md "Memory"). */

#include <setjmp.h>

typedef struct TyList { long len, cap; long *v; } TyList;

/* the collector (os/lib/tygc.c). Every block of the runtime comes from
 * here: ty_gcalloc for words that may hold pointers (zeroed, scanned),
 * ty_gcleaf for text and bytes (never scanned), ty_gcfin for a scanned
 * block that needs fin(p) when it is freed. The roots are the stack and
 * the data and bss, found conservatively; the runtime must not keep the
 * only pointer to a block in memory from plain malloc. */
void *ty_gcalloc(long n);
void *ty_gcleaf(long n);
void *ty_gcfin(long n, void (*fin)(void *));
void ty_gccollect(void);
void ty_gcinit(char **argv);

/* exceptions (os/lib/tyexc.c). A class is its name; the runtime knows
 * the builtin hierarchy, ty_defclass adds a program's own classes. A
 * try pushes a TyTry on the stack of handlers and calls setjmp in the
 * function itself; ty_raise pops the top handler and longjmps to it. */
typedef struct TyExc {
    char *cls;                                /* the class name */
    char *str, *args;                         /* str(e), and repr(e) is cls(args) */
    char *repr;                               /* or this, when not 0 */
    long code;                                /* SystemExit: the status; OSError: errno; HTTPError: the code */
    long msg;                                 /* SystemExit: 1 when it has a message */
    long vcode;                               /* SSLCertVerificationError: verify_code */
    char *vmsg;                               /* and verify_message */
    char *strerror, *filename;                /* OSError: e.strerror, e.filename (0: None) */
} TyExc;
typedef struct TyTry { jmp_buf jb; struct TyTry *prev; } TyTry;
extern TyTry *ty_top;
extern TyExc *ty_cur;                         /* the exception being raised */
extern TyList *ty_argv;                       /* sys.argv */
void ty_init(int argc, char **argv);
void ty_check_interrupt(void);
void ty_interrupts(void);
void ty_wait_input(void);
void ty_push(TyTry *h);
void ty_pop(TyTry *h);
void ty_raise(TyExc *e);
void ty_defclass(char *name, char *base);
long ty_isa(TyExc *e, char *cls);
TyExc *ty_exnew(char *cls, char *str, char *args);
TyExc *ty_exarg(char *cls, long v, char *tc); /* cls(v) */
TyExc *ty_exos(char *cls, long err, char *text, char *path);  /* OSError(errno, text) */
TyExc *ty_oserror(long err, char *path);     /* the subclass Python picks for errno */
TyExc *ty_oserror2(long err, char *a, char *b); /* ... 'a' -> 'b' (rename, symlink) */
char *ty_exattr(TyExc *e, long which);       /* e.strerror (0), e.filename (1) */
long ty_exit(TyExc *e);                       /* sys.exit: raise SystemExit */
TyExc *ty_exitcode(long code);
TyExc *ty_exitmsg(char *msg);
char *ty_clsname(TyExc *e);
long ty_excode(TyExc *e, long http);          /* e.errno, or e.code of an HTTPError */
void ty_fail(char *kind, char *msg);          /* raise kind(msg) */
void ty_fatal(char *kind, char *msg);         /* "Kind: msg" on stderr, exit 1: where Python would not raise */

/* bytes (os/lib/tybytes.c): one byte 0..255 per element */
typedef struct TyBytes { long len; unsigned char *v; } TyBytes;
TyBytes *ty_blit(char *s, long n);
TyBytes *ty_bnew(long n);
TyBytes *ty_urandom(long n);
long ty_blen(TyBytes *b);
long ty_bget(TyBytes *b, long i);
TyBytes *ty_bslice(TyBytes *b, long lo, long hi, long step, long has);
TyBytes *ty_bcat(TyBytes *a, TyBytes *b);
TyBytes *ty_brep(TyBytes *b, long n);
long ty_bcmp(TyBytes *a, TyBytes *b);
char *ty_brepr(TyBytes *b);
long ty_bfind(TyBytes *b, TyBytes *sub, long index); /* index: ValueError when not found */
long ty_bcount(TyBytes *b, TyBytes *sub);
long ty_bhas(TyBytes *b, long byte);
TyBytes *ty_bfromlist(TyList *l);
TyBytes *ty_bzeros(long n);
TyList *ty_btolist(TyBytes *b);
char *ty_bdecode(TyBytes *b, char *enc);
char *ty_bdecode2(TyBytes *b, char *enc, char *errors);
TyBytes *ty_sencode(char *s, char *enc);
TyBytes *ty_sencode2(char *s, char *enc, char *errors);
char *ty_bhex(TyBytes *b);
TyBytes *ty_bfromhex(char *s);
TyList *ty_bsplit(TyBytes *b, TyBytes *sep);  /* sep 0: runs of white space */
TyList *ty_bsplitn(TyBytes *b, TyBytes *sep, long max);  /* at most max cuts (< 0: all) */
TyBytes *ty_bjoin(TyBytes *sep, TyList *xs);
TyBytes *ty_bstrip(TyBytes *b, long how);
TyBytes *ty_bcase(TyBytes *b, long upper);
TyBytes *ty_breplace(TyBytes *b, TyBytes *old, TyBytes *new_);
long ty_bstarts(TyBytes *b, TyBytes *p);
long ty_bends(TyBytes *b, TyBytes *p);
long ty_bis(TyBytes *b, long kind);           /* 0 digit, 1 alpha, 2 space */
long ty_sindexof(char *s, char *sub);         /* str.index */
TyList *ty_slist(char *s);                    /* list(s) */

/* int */
long ty_floordiv(long a, long b);
long ty_mod(long a, long b);
long ty_pow(long a, long b);
long ty_abs(long a);
long ty_checkstep(long step);                 /* range() step 0 is an error */
long ty_index_of(long i, long n, char *what);  /* a negative i from the end; IndexError(what) */
long ty_slice_ix(long n, long *lo, long hi, long *step, long has); /* slice.indices(): the count */

/* comparing and printing any value by its type code */
long ty_cmp(long a, long b, char *tc);        /* <0, 0, >0 */
char *ty_tcnext(char *tc);                    /* the type code after the one at tc */
char *ty_repr(long v, char *tc);
char *ty_str(long v, char *tc);
void ty_print(long v, char *tc);
void ty_puts(char *s);
long ty_minmax(long a, long b, char *tc, long max);

/* str */
long ty_slen(char *s);
long ty_strue(char *s);
char *ty_scat(char *a, char *b);
char *ty_scatn(long n, ...);
char *ty_srep(char *s, long n);
char *ty_sindex(char *s, long i);
char *ty_sslice(char *s, long lo, long hi, long step, long has);
char *ty_chr(long c);
long ty_ord(char *s);
long ty_sfind(char *s, char *sub);
long ty_scontains(char *s, char *sub);
long ty_ssearch(char *s, char *sub, long lo, long hi, long has, long mode);
/* Fetch a character and advance a native-char offset. */
#ifdef __trivm__
#define ty_snext(s, offset) ty_chr((unsigned char)(s)[(*(offset))++])
#else
char *ty_snext(char *s, long *offset);
#endif
char *ty_sformat(char *s, char *spec);
char *ty_sfields(char *fmt, TyList *args);
char *ty_spercent(char *fmt, long v, char *tc);
long ty_int(char *s);
char *ty_sjoin(char *sep, TyList *xs);
TyList *ty_ssplit(char *s, char *sep);        /* sep 0: runs of white space */
TyList *ty_ssplitn(char *s, char *sep, long max);   /* at most max cuts (< 0: all) */
char *ty_sstrip(char *s, long how);           /* 1 left, 2 right, 3 both */
char *ty_scase(char *s, long upper);
long ty_sstarts(char *s, char *p);
long ty_sends(char *s, char *p);
char *ty_sreplace(char *s, char *old, char *new_);
long ty_sis(char *s, long kind);              /* 0 digit, 1 alpha, 2 space */
char *ty_sjustify(char *s, long width, char *fill, long mode);
char *ty_szfill(char *s, long width);
char *ty_stitle(char *s);
char *ty_scapitalize(char *s);
char *ty_sswapcase(char *s);
long ty_siscase(char *s, long kind);          /* 3 upper, 4 lower, 5 alnum */
TyList *ty_spartition(char *s, char *sep, long rev);
TyList *ty_ssplitlines(char *s, long keep);
char *ty_sremoveprefix(char *s, char *p);
char *ty_sremovesuffix(char *s, char *p);

/* list */
TyList *ty_lnew(long n);
TyList *ty_lit(long n, ...);
long ty_llen(TyList *l);
long ty_lget(TyList *l, long i);
long ty_lset(TyList *l, long i, long v);
long ty_lappend(TyList *l, long v);
long ty_lpop(TyList *l, long i, long has);
long ty_linsert(TyList *l, long i, long v);
long ty_lindex(TyList *l, long v, char *tc);
long ty_lfind(TyList *l, long v, char *tc);
long ty_lreverse(TyList *l);
long ty_lsort(TyList *l, char *tc);
TyList *ty_lsorted(TyList *l, char *tc);
TyList *ty_lcat(TyList *a, TyList *b);
long ty_lextend(TyList *l, TyList *m);        /* l += m, in place */
long ty_limul(TyList *l, long n);             /* l *= n, in place */
TyList *ty_lrep(TyList *l, long n);
TyList *ty_lslice(TyList *l, long lo, long hi, long step, long has);
long ty_lext(TyList *l, long tcmax, char *tc); /* min (0) / max (1) of a list */
long ty_lsum(TyList *l);
TyList *ty_range(long start, long stop, long step);

/* the one-shot iterators of enumerate(), zip() and reversed(). Every
 * input is a TyList, or another TyIter when its flag is 1; ty_itnext
 * writes the next boxed element and returns whether there was one. */
typedef struct TyIter TyIter;
TyIter *ty_enumerate(long obj, long isiter, long start);
TyIter *ty_zip2(long a, long aiter, long b, long biter);
TyIter *ty_zip3(long a, long aiter, long b, long biter, long c, long citer);
TyIter *ty_revlist(TyList *l);
TyIter *ty_revrange(long start, long stop, long step);
long ty_itnext(TyIter *it, long *out);
TyList *ty_itlist(TyIter *it);
long ty_isum(TyIter *it);
TyList *ty_isorted(TyIter *it, char *tc);
long ty_iext(TyIter *it, long max, char *tc);

/* dict and set (os/lib/tydict.c): entries in insertion order, TY_DENT
 * words each: live (1, or 0 once deleted), hash, key, value. tc is the
 * table's type code ("D" key value, "S" key): keys hash and compare by
 * it. idx: open addressing, entry + 1, 0 empty, -1 deleted. */
#define TY_DENT 4
typedef struct TyDict {
    long len, used, cap;                      /* live entries, entries used (live or dead), room */
    long *ent;
    long *idx, nidx;
    char *tc;
} TyDict;
long ty_hash(long v, char *tc);
TyDict *ty_dnew(char *tc);
TyDict *ty_dlit(char *tc, long n, ...);       /* n keys and values (a set: n keys) */
long ty_dlen(TyDict *d);
long ty_dset(TyDict *d, long k, long v);
long ty_dhas(TyDict *d, long k);
long ty_dget(TyDict *d, long k);              /* KeyError */
long ty_dgetd(TyDict *d, long k, long dflt);
long ty_dsetdefault(TyDict *d, long k, long v);
long ty_ddel(TyDict *d, long k);
long ty_dpop(TyDict *d, long k, long dflt, long has);
TyList *ty_dpopitem(TyDict *d);
long ty_dupdate(TyDict *d, TyDict *e);
long ty_dclear(TyDict *d);
TyDict *ty_dcopy(TyDict *d);
long ty_dnext(TyDict *d, long i, long n0, long left);  /* for loops: the next entry, or -1 */
TyList *ty_dlist(TyDict *d, long what);       /* 0 keys, 1 values, 2 items */
long ty_dvhas(TyDict *d, long v);
long ty_dihas(TyDict *d, TyList *kv);
long ty_deq(TyDict *a, TyDict *b);
TyDict *ty_sfromlist(char *tc, TyList *l);
long ty_sremove(TyDict *d, long k);
long ty_sdiscard(TyDict *d, long k);
TyDict *ty_sop(TyDict *a, TyDict *b, long op, long inplace);   /* op '|', '&', '-', '^' */
long ty_ssubset(TyDict *a, TyDict *b);
long ty_ldel(TyList *l, long i);              /* del xs[i] */

/* socket, select and urllib.request (os/lib/tynet.c); the constants
 * are trinix's */
#define TY_AF_UNIX 1
#define TY_AF_INET 2
#define TY_SOCK_STREAM 1
#define TY_SOCK_DGRAM 2
#define TY_SOL_SOCKET 1
#define TY_SO_REUSEADDR 2
#define TY_SHUT_RD 0
#define TY_SHUT_WR 1
#define TY_SHUT_RDWR 2
/* A socket's bytes go through io: 0 for a plain socket, the TLS layer
 * (ports/tls) after ssl's wrap_socket. recv returns > 0 bytes, or 0 at
 * the end of the stream; both raise on errors. refs counts the open
 * makefile() objects: close() waits for them (as CPython does). */
typedef struct TySock TySock;
typedef struct TyIo {
    long (*recv)(TySock *s, unsigned char *buf, long n);
    long (*send)(TySock *s, unsigned char *buf, long n);
    void (*close)(TySock *s);
    char *(*info)(TySock *s, long what);      /* 0 version(), 1 the cipher suite */
} TyIo;
struct TySock { long fd, type, timeout, refs, closing; TyIo *io; void *tls; long family; };  /* timeout: ms, -1 none */
/* a file of makefile(): mode TY_FREAD | TY_FWRITE (| TY_FTEXT for str) */
#define TY_FREAD 1
#define TY_FWRITE 2
#define TY_FTEXT 4
typedef struct TyFile {
    TySock *s;
    long mode, closed, eof;
    unsigned char *rb; long rpos, rlen;       /* read buffer */
    unsigned char *wb; long wlen;             /* write buffer */
    void *fp;                                 /* open(): the stdio FILE (tyfile.c); 0 for a socket's */
} TyFile;
/* an urlopen() response: the body is read as it comes, from f */
typedef struct TyResp {
    long status;
    char *reason, *head;                      /* head: the header lines */
    TyFile *f;
    long left;                                /* body bytes left: Content-Length, or -1 until the end */
    long chunked, chunk;                      /* chunked: bytes left in this chunk, -1 before the next size line */
    long done;
} TyResp;
TySock *ty_socket(long family, long type);
long ty_sconnect(TySock *s, TyList *addr);
long ty_sbind(TySock *s, TyList *addr);
/* AF_UNIX: the address is a path (docs/TRYTON-NET.md "Unix-domain sockets") */
TyList *ty_socketpair(long type);
long ty_sconnectu(TySock *s, char *path);
long ty_sbindu(TySock *s, char *path);
TyList *ty_sacceptu(TySock *s);
long ty_ssendtou(TySock *s, TyBytes *b, char *path);
TyList *ty_srecvfromu(TySock *s, long n);
char *ty_snameu(TySock *s, long peer);
long ty_slisten(TySock *s, long backlog);
TyList *ty_saccept(TySock *s);
long ty_ssend(TySock *s, TyBytes *b);
long ty_ssendall(TySock *s, TyBytes *b);
long ty_ssendto(TySock *s, TyBytes *b, TyList *addr);
TyBytes *ty_srecv(TySock *s, long n);
TyList *ty_srecvfrom(TySock *s, long n);
long ty_ssettimeout(TySock *s, long seconds);
long ty_ssetsockopt(TySock *s, long level, long opt, long v);
TyList *ty_sname(TySock *s, long peer);
long ty_sfileno(TySock *s);
long ty_sshutdown(TySock *s, long how);
long ty_sclose(TySock *s);
char *ty_gethostbyname(char *name);
TyList *ty_select(TyList *r, TyList *w, TyList *x, long timeout);
TySock *ty_create_connection(TyList *addr, long timeout);
long ty_sockrecv(TySock *s, unsigned char *buf, long n);   /* one recv on the fd */
long ty_socksend(TySock *s, unsigned char *buf, long n);   /* one send on the fd */
long ty_sread(TySock *s, unsigned char *buf, long n);      /* through io */
void ty_swriteall(TySock *s, unsigned char *buf, long n);
char *ty_sinfo(TySock *s, long what);         /* version(), cipher()[0] of a TLS socket */
TyList *ty_scipher(TySock *s);

/* makefile() and its files (os/lib/tyio.c) */
TyFile *ty_makefile(TySock *s, long mode);
TyBytes *ty_ioread(TyFile *f, long n);        /* n < 0: to the end */
TyBytes *ty_ioreadline(TyFile *f);
char *ty_iotread(TyFile *f, long n);
char *ty_iotreadline(TyFile *f);
long ty_iowrite(TyFile *f, TyBytes *b);
long ty_iotwrite(TyFile *f, char *s);
long ty_ioflush(TyFile *f);
long ty_ioclose(TyFile *f);
long ty_iofill(TyFile *f);                    /* more bytes into the read buffer; 0 at the end */
TyList *ty_ioreadlines(TyFile *f);

/* open() and its files (os/lib/tyfile.c): the methods are in tyio.c. */
TyFile *ty_open(char *path, char *fmode, long mode);
long ty_ffill(TyFile *f);
#ifdef __trivm__
char *ty_ftext(TyFile *f, long n, long line);
#endif
void ty_fput(TyFile *f, char *p, long n);
long ty_fflush(TyFile *f);
long ty_fclose(TyFile *f);
TyFile *ty_stdfile(long fd);                  /* sys.stdout (1), sys.stderr (2) */
long ty_edverify(TyBytes *pk, TyBytes *sig, TyBytes *msg);   /* tryton.ed25519_verify: ports/tls/tyhash.c */
TyBytes *ty_tbread(char *path);               /* tryton.tbytes_read: the byte view */
long ty_tbwrite(char *path, TyBytes *b);

/* os, os.path, shutil (os/lib/tyos.c) */
typedef struct TyStat { long mode, size, mtime, uid, gid, nlink, ino; } TyStat;
TyList *ty_listdir(char *path);
long ty_mkdir(char *path, long mode);
long ty_makedirs(char *path, long mode, long exist_ok);
long ty_remove(char *path);
long ty_rmdir(char *path);
long ty_rename(char *a, char *b);
long ty_symlink(char *target, char *path);
char *ty_readlink(char *path);
long ty_chmod(char *path, long mode);
TyStat *ty_stat(char *path, long follow);
long ty_getsize(char *path);
long ty_pathis(char *path, long what);        /* 0 exists, 1 isdir, 2 isfile, 3 islink */
TyList *ty_psplit(char *p);
TyList *ty_diskusage(char *path);
char *ty_dirname(char *p);
char *ty_basename(char *p);
TyList *ty_splitext(char *p);
char *ty_pjoin(long n, ...);
char *ty_getcwd(void);
long ty_chdir(char *path);
long ty_getpid(void);
TyDict *ty_environ(void);
char *ty_getenv(char *k, char *dflt);
long ty_setenv(char *k, char *v);
long ty_unsetenv(char *k);
long ty_rmtree(char *path);
char *ty_copyfile(char *src, char *dst);

/* subprocess.run (os/lib/typroc.c); out and err: str or bytes, 0 when
 * not captured */
typedef struct TyProc { TyList *args; long rc; long out, err; } TyProc;
TyProc *ty_run(TyList *args, long flags, char *cwd, long input);
long ty_proccheck(TyProc *r);
TyExc *ty_procerror(long rc, TyList *args);

/* hashlib (ports/tls/tyhash.c, in libtls.a): alg 0 sha256, 1 sha512, 2 sha1 */
typedef struct TyHash TyHash;
TyHash *ty_hnew(long alg, TyBytes *data);
long ty_hupdate(TyHash *h, TyBytes *b);
TyBytes *ty_hdigest(TyHash *h);
char *ty_hhex(TyHash *h);
TyHash *ty_hcopy(TyHash *h);
long ty_hsize(TyHash *h);
long ty_hblock(TyHash *h);
char *ty_hname(TyHash *h);

/* sqlite3 (ports/sqlite/tysql.c, in libsqlite3.a with SQLite, which ty
 * links when a program imports sqlite3): a connection and a cursor;
 * parameters are a TyList with their type code, rows come back as the
 * type code the program asks for ("(is)", "L(is)") */
typedef struct TyQCon TyQCon;
typedef struct TyQCur TyQCur;
TyQCon *ty_qconnect(char *path);
long ty_qcommit(TyQCon *c);
long ty_qrollback(TyQCon *c);
long ty_qclose(TyQCon *c);
long ty_qtotal(TyQCon *c);
long ty_qintx(TyQCon *c);
long ty_qexit(TyQCon *c, long ok);             /* with con: commit (ok) or roll back */
TyQCur *ty_qcursor(TyQCon *c);
long ty_qcurclose(TyQCur *k);
TyQCur *ty_qexec(TyQCur *k, char *sql, TyList *p, char *tc);
TyQCur *ty_qexecmany(TyQCur *k, char *sql, TyList *seq, char *tc);
TyQCur *ty_qscript(TyQCur *k, char *sql);
TyQCur *ty_qcexec(TyQCon *c, char *sql, TyList *p, char *tc);
TyQCur *ty_qcexecmany(TyQCon *c, char *sql, TyList *seq, char *tc);
TyQCur *ty_qcscript(TyQCon *c, char *sql);
long ty_qrowcount(TyQCur *k);
long ty_qlastrowid(TyQCur *k);
TyList *ty_qfetchone(TyQCur *k, char *tc);
TyList *ty_qfetch(TyQCur *k, long n, char *tc);  /* fetchall (n < 0), fetchmany(n) */

/* zlib (ports/gzip/tyzlib.c, in /usr/lib/libz.a: ty links it when a
 * program imports zlib) */
typedef struct TyZobj TyZobj;
TyBytes *ty_zcomp(TyBytes *data, long level);
TyBytes *ty_zdecomp(TyBytes *data);
TyZobj *ty_znew(void);
TyBytes *ty_zdo(TyZobj *z, TyBytes *data);    /* .decompress(data) */
TyBytes *ty_zunused(TyZobj *z);
long ty_zeof(TyZobj *z);

/* the tryton module: base 27 (tybytes.c) */
char *ty_b27enc(TyBytes *b);
TyBytes *ty_b27dec(char *s);

/* json (os/lib/tyjson.c) */
char *ty_jdumps(long v, char *tc, long hasindent, long indent, long sort, long ascii, TyList *seps);
long ty_jloads(char *s, char *tc);

/* urllib.request (os/lib/tyhttp.c). ctx: an ssl context or 0 */
typedef struct TyCtx TyCtx;
TyResp *ty_urlopen(char *url, long timeout, TyCtx *ctx);
TyBytes *ty_rread(TyResp *r, long n);         /* n < 0: all */
TyBytes *ty_rreadline(TyResp *r);
long ty_rstatus(TyResp *r);
char *ty_rreason(TyResp *r);
char *ty_rheader(TyResp *r, char *name, char *dflt);
extern void (*ty_tls_wrap)(TySock *s, TyCtx *ctx, char *host);   /* set by ty_ssl_init */
extern void (*ty_tls_free)(void *tls);       /* frees a socket's TLS state; set by ty_ssl_init */
void ty_sockfin(void *s);                     /* a socket that is collected: its fd closed */

/* ssl (ports/tls/tytls.c, in /usr/lib/libtls.a: ty links it when a
 * program imports ssl or urllib.request) */
#define TY_PROTOCOL_TLS_CLIENT 16
void ty_ssl_init(void);
TyCtx *ty_ssl_context(char *cafile, long defaults);
char *ty_ssl_protocol(long protocol);         /* checks SSLContext's argument */
long ty_ssl_load(TyCtx *c, char *cafile);     /* cafile 0: the system's bundle */
TySock *ty_ssl_wrap(TyCtx *c, TySock *s, char *host);
long ty_ssl_vcode(TyExc *e);                  /* in libc (tyexc.c) */
char *ty_ssl_vmsg(TyExc *e);
long ty_rclose(TyResp *r);

/* open(path).read() and the tnn module (os/lib/tylib.c) */
typedef struct tnn_model TyModel;             /* <tnn.h> */
char *ty_fread(char *path);
char *ty_stdin_read(void);
long ty_stdin_isatty(void);
char *ty_input(char *prompt);
TyModel *ty_nload(char *path);
TyList *ty_nforward(TyModel *m, TyList *x);
long ty_nargmax(TyList *xs);
TyList *ty_nplanes(TyList *x, long n);
TyList *ty_ndense(TyModel *m, long i, TyList *p);
TyList *ty_nrequant(TyList *v, long levels);
TyList *ty_nshape(TyModel *m, long i);
char *ty_nname(TyModel *m);
long ty_nattr(TyModel *m, long which);        /* 0 levels, 1 planes, 2 nlayers */
/* tnn's language-model functions (os/lib/tylm.c) */
TyList *ty_lencode(TyModel *m, char *s);
char *ty_lpiece(TyModel *m, long tok);
long ty_lembed(TyModel *m, long tok);
long ty_lattn(TyModel *m, long l, long pos);
long ty_lmlp(TyModel *m, long l);
long ty_lhead(TyModel *m);
long ty_llogit(TyModel *m, long i);
long ty_lsetlogit(TyModel *m, long i, long v);
long ty_lsample(TyModel *m, long temp, long r);
TyList *ty_lcdf(TyModel *m, long tok);
TyList *ty_lfindcdf(TyModel *m, long cum);
long ty_ltotalfreq(TyModel *m);
long ty_lmodelid(TyModel *m);
long ty_lslots(TyModel *m, long n, long ctx);
long ty_luseslot(TyModel *m, long i);
long ty_lattr(TyModel *m, long which);        /* 0 ctx, 1 dim, 2 vocab, 3 eos */

/* closure environments of nested functions: one word a value, scanned
 * like a list. v[i] is typed by the program; the union member makes the
 * generated lvalue have that type. */
typedef union TyWord {
    long i;
    char *s;
    TyList *l;
    TyBytes *y;
    TyExc *x;
    TyModel *m;
    TySock *so;
    TyResp *r;
    TyFile *f;
    TyCtx *c;
    TyStat *st;
    TyProc *p;
    TyHash *h;
    TyQCon *qc;
    TyQCur *qr;
    TyZobj *z;
    TyDict *d;
    TyIter *it;
} TyWord;
typedef struct TyEnv { struct TyEnv *up; long n; TyWord v[1]; } TyEnv;
TyEnv *ty_envnew(long n, TyEnv *up);
TyEnv *ty_envup(TyEnv *e, long n);

/* ternary builtins: one instruction each on trivm, plain C elsewhere
 * (<tern.h>) */
#include <tern.h>
#define ty_tsum(x) t_sum(x)
#define ty_tdot(a, b) t_dot(a, b)
#define ty_tmul(a, b) t_mul(a, b)
#define ty_tmin(a, b) t_min(a, b)
#define ty_tmax(a, b) t_max(a, b)
#define ty_tshl(x, n) t_shl(x, n)

/* term: one terminal session and one history editor per process. All output
 * helpers return strings; frame submits the composed screen in one write. */
long ty_term_start(void);
void ty_term_stop(void);
TyList *ty_term_size(void);                 /* [rows, columns] */
char *ty_term_key(long milliseconds);       /* empty on timeout, EOF on hangup */
char *ty_term_decode(char *sequence);
void ty_term_frame(char *s);
char *ty_term_move(long row, long col);     /* zero based */
char *ty_term_style(long fg, long bg, long bold); /* -1 default, else 0..7 */
long ty_term_columns(char *s);
char *ty_term_cut(char *s, long start, long count);
char *ty_term_view(char *text, long width, long height, long offset);
char *ty_term_paint(TyList *lines, TyList *styles, long width, long height, long offset);
char *ty_term_status(char *text, long width);
char *ty_term_line(char *key);              /* submit, eof, cancel, or empty */
char *ty_term_text(void);
TyList *ty_term_history(void);               /* oldest first */
void ty_term_sethistory(TyList *lines);
char *ty_term_editor(long width);
int ty_term_pasting(void);
char *ty_term_answer(char *key);            /* y, n, a, or empty */

/* time: whole seconds (v1 has no floats); sleep resumes after a caught
 * signal and lets a pending Ctrl-C raise KeyboardInterrupt */
long ty_time(void);                         /* seconds since 1970 */
long ty_monotonic(void);                    /* seconds since power-on */
long ty_monotonic_ms(void);                 /* milliseconds since power-on */
void ty_sleep(long seconds);
void ty_sleep_ms(long milliseconds);

/* random: CPython's MT19937; os/lib/tyrandom.c */
void ty_rseed(long n);
void ty_rseed0(void);
long ty_rbits(long k);
long ty_rrange1(long stop);
long ty_rrange(long start, long stop, long step, long hasstep);
long ty_rint(long a, long b);
long ty_rchoicel(TyList *xs);
char *ty_rchoices(char *s);
void ty_rshuffle(TyList *xs);
TyList *ty_rsample(TyList *population, long k);
#endif
