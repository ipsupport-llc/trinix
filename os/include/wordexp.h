#ifndef _WORDEXP_H
#define _WORDEXP_H
/* <wordexp.h> - shell word expansion (os/lib/wordexp.c). The words go
 * to /bin/sh (`eval set -- words`), which expands them as it would a
 * command's arguments: tildes, parameters, commands, arithmetic, field
 * splitting, pathnames, quotes. Before that libc refuses an unquoted
 * newline | & ; < > ( ) { } (WRDE_BADCHAR), unbalanced quotes
 * (WRDE_SYNTAX) and, with WRDE_NOCMD, a command substitution
 * (WRDE_CMDSUB). With WRDE_UNDEF an unset variable is WRDE_BADVAL; a
 * shell error otherwise is WRDE_SYNTAX. Its messages go to stderr only
 * with WRDE_SHOWERR. */
#include <stddef.h>
typedef struct { size_t we_wordc; char **we_wordv; size_t we_offs; } wordexp_t;
#define WRDE_DOOFFS  1                  /* we_offs null pointers first */
#define WRDE_APPEND  2                  /* add to the words of an earlier call */
#define WRDE_NOCMD   4
#define WRDE_REUSE   8                  /* we was used before: free it first */
#define WRDE_SHOWERR 16
#define WRDE_UNDEF   32
#define WRDE_NOSPACE 1
#define WRDE_BADCHAR 2
#define WRDE_BADVAL  3
#define WRDE_CMDSUB  4
#define WRDE_SYNTAX  5
int wordexp(const char *words, wordexp_t *we, int flags);
void wordfree(wordexp_t *we);
#endif
