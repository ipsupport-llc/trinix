/* compat.h - trinix's part of jq (ports/jq/TRINIX.md). On trivm a file,
 * the console and argv carry characters, one code point a tryte, while
 * jq keeps its strings as UTF-8 bytes; these convert at the edges, as
 * jq's Windows code does for UTF-16 (main.c's wmain, util.c's fopen).
 * Nothing here on binary machines, where text is UTF-8 already. */
#ifndef JQ_TRINIX_COMPAT_H
#define JQ_TRINIX_COMPAT_H
#ifdef __trivm__
#include <stdio.h>

char *jq_tb_utf8(const char *text);       /* text as UTF-8 bytes (malloc'd) */
char *jq_tb_text(const char *utf8);       /* UTF-8 bytes as text (malloc'd) */
/* the UTF-8 bytes of f's next characters, at most n, never a character
 * cut: up to and with a newline (fgetline), or as many as fit (fread);
 * the count, 0 at the end of f */
size_t jq_tb_fgetline(char *buf, size_t n, FILE *f);
size_t jq_tb_fread(char *buf, size_t n, FILE *f);
void jq_tb_fwrite(const char *s, size_t len, FILE *f);   /* UTF-8 out as text */
int jq_tb_fprintf(FILE *f, const char *fmt, ...);
FILE *jq_tb_fopen(const char *name, const char *mode);   /* a UTF-8 name */

/* jq's messages carry UTF-8 (a file name, a string in an error) */
#define fprintf jq_tb_fprintf
#endif
#endif
