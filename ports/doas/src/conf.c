/* $OpenBSD: parse.y,v 1.10 2015/07/24 06:36:42 zhuk Exp $ */
/*
 * Copyright (c) 2015 Ted Unangst <tedu@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

/* The OpenDoas grammar is parsed directly. The lexer is from parse.y. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "doas.h"

enum {
	TPERMIT = 256, TDENY, TAS, TCMD, TARGS, TNOPASS,
	TNOLOG, TPERSIST, TKEEPENV, TSETENV, TSTRING
};

struct rule **rules;
size_t nrules;

static FILE *input;
static int token, line;
static const char *word;

static void
bad(const char *message)
{
	errx(1, "%s at line %d", message, line);
}

static int
confchar(void)
{
	int c = getc(input);
	/* A negative tryte can have the same value as EOF on trivm. */
	if (c == EOF && !feof(input) && !ferror(input))
		bad("invalid character");
	return c;
}

static struct keyword {
	const char *word;
	int token;
} keywords[] = {
	{ "deny", TDENY },
	{ "permit", TPERMIT },
	{ "as", TAS },
	{ "cmd", TCMD },
	{ "args", TARGS },
	{ "nopass", TNOPASS },
	{ "nolog", TNOLOG },
	{ "persist", TPERSIST },
	{ "keepenv", TKEEPENV },
	{ "setenv", TSETENV },
};

static int
lex(void)
{
	char buf[1024], *ebuf, *p, *str;
	int c, quotes = 0, escape = 0, quoted = 0, has_quotes = 0;
	size_t i;

	p = buf;
	ebuf = buf + sizeof(buf);

repeat:
	/* skip whitespace first */
	do {
		c = confchar();
	} while (c == ' ' || c == '\t');

	/* check for special one-character constructions */
	switch (c) {
		case '\n':
		case '{':
		case '}':
			return c;
		case '#':
			/* skip comments; NUL is allowed; no continuation */
			while ((c = confchar()) != '\n')
				if (c == EOF)
					goto eof;
			return c;
		case EOF:
			goto eof;
	}

	/* parsing next word */
	for (;; c = confchar()) {
		switch (c) {
		case '\0':
			bad("NUL in configuration");
			break;
		case '\\':
			quoted = 1;
			escape = !escape;
			if (escape)
				continue;
			break;
		case '\n':
			if (quotes)
				bad("unterminated quotes");
			if (escape) {
				quoted = 1;
				escape = 0;
				line++;
				continue;
			}
			goto eow;
		case EOF:
			if (escape)
				bad("unterminated escape");
			if (quotes)
				bad("unterminated quotes");
			goto eow;
			/* FALLTHROUGH */
		case '{':
		case '}':
		case '#':
		case ' ':
		case '\t':
			if (!escape && !quotes)
				goto eow;
			break;
		case '"':
			if (!escape) {
				quotes = !quotes;
				quoted = 1;
				has_quotes = 1;
				continue;
			}
		}
		*p++ = c;
		if (p == ebuf)
			bad("configuration word too long");
		escape = 0;
	}

eow:
	*p = 0;
	if (c != EOF)
		ungetc(c, input);
	if (p == buf) {
		/*
		 * There could be a number of reasons for empty buffer,
		 * and we handle all of them here, to avoid cluttering
		 * the main loop.
		 */
		if (c == EOF)
			goto eof;
		else if (!has_quotes)    /* accept, e.g., empty args: cmd foo args "" */
			goto repeat;
	}
	if (!quoted) {
		for (i = 0; i < sizeof(keywords) / sizeof(keywords[0]); i++) {
			if (strcmp(buf, keywords[i].word) == 0)
				return keywords[i].token;
		}
	}
	if ((str = strdup(buf)) == NULL)
		err(1, "copying configuration word");
	word = str;
	return TSTRING;

eof:
	if (ferror(input))
		bad("input error reading config");
	return 0;
}


static void
next(void)
{
	if (token == '\n')
		line++;
	token = lex();
}

static const char *
takeword(const char *missing)
{
	const char *value = word;
	if (token != TSTRING)
		bad(missing);
	next();
	return value;
}

static const char **
wordlist(void)
{
	size_t n = 0, capacity = 8;
	const char **list = reallocarray(NULL, capacity, sizeof(*list));
	if (!list)
		err(1, "allocating configuration list");

	while (token == TSTRING) {
		if (n + 1 == capacity) {
			capacity *= 2;
			list = reallocarray(list, capacity, sizeof(*list));
			if (!list)
				err(1, "growing configuration list");
		}
		list[n++] = takeword("expected a word");
	}
	list[n] = NULL;
	return list;
}

static void
options(struct rule *r)
{
	for (;;) {
		switch (token) {
		case TNOPASS:
			r->options |= NOPASS;
			break;
		case TNOLOG:
			r->options |= NOLOG;
			break;
		case TKEEPENV:
			r->options |= KEEPENV;
			break;
		case TPERSIST:
			r->options |= PERSIST;
			break;
		case TSETENV:
			if (r->envlist)
				bad("can't have two setenv sections");
			next();
			if (token != '{')
				bad("expected '{' after setenv");
			next();
			r->envlist = wordlist();
			if (token != '}')
				bad("expected '}' after environment list");
			break;
		default:
			return;
		}
		if ((r->options & (NOPASS|PERSIST)) == (NOPASS|PERSIST))
			bad("can't combine nopass and persist");
		next();
	}
}

void
parse_rules(FILE *conf)
{
	size_t capacity = 0;

	input = conf;
	line = 1;
	next();
	while (token) {
		if (token == '\n') {
			next();
			continue;
		}
		struct rule *r = calloc(1, sizeof(*r));
		if (!r)
			err(1, "allocating rule");
		if (token == TPERMIT) {
			r->action = PERMIT;
			next();
			options(r);
		} else if (token == TDENY) {
			r->action = DENY;
			next();
		} else
			bad("expected permit or deny");

		r->ident = takeword("expected identity");
		if (token == TAS) {
			next();
			r->target = takeword("expected target user");
		}
		if (token == TCMD) {
			next();
			r->cmd = takeword("expected command");
			if (token == TARGS) {
				next();
				r->cmdargs = wordlist();
			}
		}
		if (token != '\n')
			bad("expected end of line");
		if (nrules == capacity) {
			capacity = capacity ? 2 * capacity : 16;
			rules = reallocarray(rules, capacity, sizeof(*rules));
			if (!rules)
				err(1, "allocating rules");
		}
		rules[nrules++] = r;
		next();
	}
}
