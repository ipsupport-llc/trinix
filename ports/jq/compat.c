/* compat.c - trinix's part of jq on trivm (compat.h, TRINIX.md): jq's
 * UTF-8 strings to and from trinix's characters, through the byte view
 * (<tbytes.h>). A character is a tryte v: v >= 0 is U+v, v < 0 is
 * U+(0x10000 - v); a code point no tryte holds becomes '?'. */
#ifdef __trivm__
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <tbytes.h>
#include "compat.h"
#include "src/jv_unicode.h"

char *jq_tb_utf8(const char *text)
{
	size_t n = strlen(text), i, k = 0;
	char *r = malloc(4 * n + 1);
	unsigned char b[4];
	for (i = 0; i < n; i++) {
		int m = tb_encode(text[i], b), j;
		for (j = 0; j < m; j++) r[k++] = b[j];
	}
	r[k] = 0;
	return r;
}

char *jq_tb_text(const char *utf8)
{
	const char *p = utf8, *end = utf8 + strlen(utf8);
	char *r = malloc(end - utf8 + 1), *o = r;
	int c;
	while ((p = jvp_utf8_next(p, end, &c))) {
		if (c >= 0 && c <= 9841) *o++ = c;
		else if (c > 0x10000 && c <= 0x10000 + 9841) *o++ = 0x10000 - c;
		else *o++ = '?';
	}
	*o = 0;
	return r;
}

/* the bytes of f's next characters into buf while 4 more fit in n,
 * up to a newline if line */
static size_t tb_get(char *buf, size_t n, FILE *f, int line)
{
	size_t k = 0;
	unsigned char b[4];
	int c;
	while (k + 4 <= n) {
		c = getc(f);              /* a tryte -1 (U+10001) is not EOF */
		if (c == EOF && (feof(f) || ferror(f))) break;
		int m = tb_encode(c, b), j;
		for (j = 0; j < m; j++) buf[k++] = b[j];
		if (line && c == '\n') break;
	}
	return k;
}

size_t jq_tb_fgetline(char *buf, size_t n, FILE *f)
{
	return tb_get(buf, n, f, 1);
}

size_t jq_tb_fread(char *buf, size_t n, FILE *f)
{
	return tb_get(buf, n, f, 0);
}

void jq_tb_fwrite(const char *s, size_t len, FILE *f)
{
	struct tbstate st;
	memset(&st, 0, sizeof st);
	tb_write(f, (const unsigned char *)s, (long)len, &st);
	tb_flush(f, &st);
}

#undef fprintf
int jq_tb_fprintf(FILE *f, const char *fmt, ...)
{
	char small[512], *s = small;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(small, sizeof small, fmt, ap);
	va_end(ap);
	if (n < 0) return n;
	if ((size_t)n >= sizeof small) {
		s = malloc(n + 1);
		va_start(ap, fmt);
		vsnprintf(s, n + 1, fmt, ap);
		va_end(ap);
	}
	jq_tb_fwrite(s, n, f);
	if (s != small) free(s);
	return n;
}

FILE *jq_tb_fopen(const char *name, const char *mode)
{
	char *t = jq_tb_text(name);
	FILE *f = fopen(t, mode);
	free(t);
	return f;
}
#else
typedef int jq_trinix_compat_empty;   /* C wants a declaration in a file */
#endif
