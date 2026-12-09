/* sh.h - the trinix shell: shared declarations.
 *
 * lex.c    tokens from source text (words keep their quotes), here-docs
 * parse.c  grammar -> command tree (POSIX sh subset)
 * expand.c words -> fields: $vars ${..} $(..) $((..)) ~ quotes, splitting
 * glob.c   patterns: case, ${x%pat} trimming, path expansion
 * vars.c   shell variables, export, readonly, VAR=x prefixes
 * redir.c  redirections, and saving/restoring the shell's own fds
 * exec.c   running trees: pipelines, jobs, functions, $(..)
 * builtin.c cd pwd export set test read ... and main()
 * alias.c  alias, unalias, and expanding an alias in a simple command
 * edit.c   interactive line editing, history, completion, PS1
 * jobs.c   job control: the job table, jobs fg bg kill wait, %job
 */
#ifndef SH_H
#define SH_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

/* ---- tokens ---- */
enum { T_WORD = 1, T_NL, T_SEMI, T_DSEMI, T_AMP, T_AND, T_OR, T_PIPE, T_LPAR, T_RPAR,
       T_REDIR, T_EOF };

/* redirection kinds */
enum { R_IN = 1, R_OUT, R_APPEND, R_DUPOUT, R_DUPIN, R_HEREDOC, R_INOUT };

struct redir {
    int fd, kind;
    char *word;            /* file name / fd number / here-doc body */
    int quoted;            /* here-doc delimiter was quoted: no expansion */
    int strip_tabs;        /* <<- */
    struct redir *next;
};

/* ---- command tree ---- */
enum { N_SIMPLE = 1, N_PIPE, N_AND, N_OR, N_SEQ, N_BG, N_NOT, N_IF, N_WHILE, N_UNTIL,
       N_FOR, N_CASE, N_BRACE, N_SUB, N_FUNC };

struct caseitem {
    char **pats;
    int npats;
    struct node *body;
    struct caseitem *next;
};

struct node {
    int kind, line;
    char **words;          /* N_SIMPLE: words; N_FOR: the list */
    int nwords, haslist;
    struct redir *redir;
    struct node *a, *b, *c;
    char *name;            /* N_FOR variable, N_FUNC name, N_CASE word */
    struct caseitem *cases;
};

/* parse status */
enum { P_OK = 0, P_EOF, P_INCOMPLETE, P_ERROR };

/* lex.c */
struct lexer {
    char *src;
    int pos, line;
    int tok;               /* current token */
    char *text;            /* word text / redirection operator */
    int rfd;               /* redirection fd (-1 = default) */
    int incomplete;        /* ran off the end inside a construct */
    int error;
    struct redir **pending_heredoc;
    int npending, pending_cap;
};
void lex_init(struct lexer *L, char *src);
void lex_next(struct lexer *L);
void lex_free(struct lexer *L);
int lex_nested(char *s, int p, int open, int close);
int is_reserved(char *w, char *kw);
int read_heredocs(struct lexer *L);

/* parse.c */
struct node *parse_complete(struct lexer *L, int *status);
void free_node(struct node *n);
char *xstrdup_(char *s);
void *xmalloc(long n);

/* expand.c */
struct fields { char **v; int n, cap; };
void fields_add(struct fields *f, char *s);
void fields_free(struct fields *f);
int expand_words(char **words, int n, struct fields *out);
char *expand_one(char *word);        /* no splitting, no globbing */
char *expand_heredoc(char *body);
char *expand_pattern(char *word);
void glob_paths(char *pat, struct fields *out);
int glob_match(char *pat, char *s);
long arith(char *expr, int *err);

/* exec.c */
extern int last_status, interactive, opt_e, opt_x, opt_u, opt_n, opt_f, lineno;
extern int last_bg, shell_pid, sub_status;
extern char *shell_zero;
extern char *script_name;
extern char **posv;
extern int posc;
extern char **pos_owned;
void pos_set(int n, char **v);
void pos_free(void);
extern int loop_depth, break_n, cont_n, returning, in_func;
extern volatile int sh_intr;            /* ^C while the interactive shell itself runs: give up the line */
int exec_node(struct node *n);
int run_string(char *src);
char *capture(char *cmd);
void sh_error(char *fmt, char *a, char *b);
void expansion_error(void);

/* vars.c */
struct sh_var { char *name, *value; int attrs; struct sh_var *next; };
struct var_save;
extern struct sh_var *sh_vars;
void vars_init(void);
char *get_var(char *name);
int set_var(char *name, char *value);
int unset_var(char *name);
int vars_attribute(int argc, char **argv);
void vars_print(void);
int apply_assignments(char **words, int n, int exported, struct var_save **scope);
void restore_vars(struct var_save *scope);

/* redir.c */
struct saved_fd;
struct redir_scope { struct saved_fd *saved; struct redir_scope *outer; };
int redir_begin(struct redir_scope *s, struct redir *r);
void redir_end(struct redir_scope *s, int keep);
int redir_child(struct redir *r);
int fd_number(char *s);

/* builtin.c */
int is_builtin(char *name);
int is_special_builtin(char *name);
int run_builtin(int argc, char **argv);
int b_alias(int argc, char **argv);
int b_unalias(int argc, char **argv);
int alias_show(char *name);
char *alias_text(char **words, int nwords, int *slot);
void alias_done(int slot);
int test_main(int argc, char **argv);
int status_of(int st);

/* edit.c */
void edit_init(void);
int edit_history_number(void);
void make_prompt(int more, char *out, long cap);
void edit_tmodes(void);
/* a line into buf: its length, 0 at the end of input, EDIT_INTR on ^C */
#define EDIT_INTR (-2)
long edit_line(char *prompt, char *buf, long cap);
int hist_list(void);

/* jobs.c */
struct job;
extern int jobctl;
void jobs_init(int interactive_start);
void jobs_off(void);
void jobs_notify(void);
int jobs_retake(void);
struct job *job_new(struct node *n, char **words, int nwords);
void job_free(struct job *j);
void job_child(struct job *j, int fg);
void job_parent(struct job *j, int pid);
int job_wait(struct job *j);
void job_background(struct job *j);
int b_jobs(int argc, char **argv);
int b_fg(int argc, char **argv);
int b_bg(int argc, char **argv);
int b_wait(int argc, char **argv);
int b_kill(int argc, char **argv);
int kill_has_job(int argc, char **argv);

#endif
