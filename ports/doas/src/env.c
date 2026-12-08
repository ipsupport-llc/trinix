/* $OpenBSD$ */
/*
 * Copyright (c) 2016 Ted Unangst <tedu@openbsd.org>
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

#include "config.h"

#include <sys/types.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <pwd.h>

#include "compat.h"
#include "doas.h"

const char *formerpath;

struct envnode {
	struct envnode *next;
	const char *key;
	const char *value;
};

struct env {
	struct envnode *head;
	size_t count;
};

static void fillenv(struct env *env, const char **envlist);

static struct envnode **
findnode(struct env *env, const char *key)
{
	struct envnode **slot = &env->head;
	while (*slot && strcmp((*slot)->key, key) < 0)
		slot = &(*slot)->next;
	return slot;
}

static void
addnode(struct env *env, const char *key, const char *value)
{
	struct envnode **slot = findnode(env, key);
	if (*slot && !strcmp((*slot)->key, key))
		return;

	struct envnode *node = malloc(sizeof(*node));
	if (!node)
		err(1, NULL);
	node->key = strdup(key);
	node->value = strdup(value);
	if (!node->key || !node->value)
		err(1, NULL);
	node->next = *slot;
	*slot = node;
	env->count++;
}

static void
delnode(struct env *env, const char *key)
{
	struct envnode **slot = findnode(env, key);
	struct envnode *node = *slot;
	if (node && !strcmp(node->key, key)) {
		*slot = node->next;
		free((char *)node->key);
		free((char *)node->value);
		free(node);
		env->count--;
	}
}

static struct env *
createenv(const struct rule *rule, const struct passwd *mypw,
    const struct passwd *targpw)
{
	static const char *copyset[] = {
		"DISPLAY", "TERM",
		NULL
	};
	struct env *env;
	u_int i;

	env = malloc(sizeof(*env));
	if (!env)
		err(1, NULL);
	env->head = NULL;
	env->count = 0;

	addnode(env, "DOAS_USER", mypw->pw_name);
	addnode(env, "HOME", targpw->pw_dir);
	addnode(env, "LOGNAME", targpw->pw_name);
	addnode(env, "PATH", getenv("PATH"));
	addnode(env, "SHELL", targpw->pw_shell);
	addnode(env, "USER", targpw->pw_name);

	fillenv(env, copyset);

	if (rule->options & KEEPENV) {
		extern char **environ;

		for (i = 0; environ[i] != NULL; i++) {
			const char *e, *eq;
			size_t len;
			char keybuf[1024];

			e = environ[i];

			/* ignore invalid or overlong names */
			if ((eq = strchr(e, '=')) == NULL || eq == e)
				continue;
			len = eq - e;
			if (len > sizeof(keybuf) - 1)
				continue;
			memcpy(keybuf, e, len);
			keybuf[len] = '\0';

			addnode(env, keybuf, eq + 1);
		}
	}

	return env;
}

static char **
flattenenv(struct env *env)
{
	char **envp;
	struct envnode *node;
	u_int i;

	envp = reallocarray(NULL, env->count + 1, sizeof(char *));
	if (!envp)
		err(1, NULL);
	i = 0;
	for (node = env->head; node; node = node->next) {
		if (asprintf(&envp[i], "%s=%s", node->key, node->value) == -1)
			err(1, NULL);
		i++;
	}
	envp[i] = NULL;
	return envp;
}

static void
fillenv(struct env *env, const char **envlist)
{
	const char *e, *eq;
	const char *val;
	char name[1024];
	u_int i;
	size_t len;

	for (i = 0; envlist[i]; i++) {
		e = envlist[i];

		/* parse out env name */
		if ((eq = strchr(e, '=')) == NULL)
			len = strlen(e);
		else
			len = eq - e;
		if (len > sizeof(name) - 1)
			continue;
		memcpy(name, e, len);
		name[len] = '\0';

		/* delete previous copies */
		delnode(env, *name == '-' ? name + 1 : name);
		if (*name == '-')
			continue;

		/* assign value or inherit from environ */
		if (eq) {
			val = eq + 1;
			if (*val == '$') {
				if (strcmp(val + 1, "PATH") == 0)
					val = formerpath;
				else
					val = getenv(val + 1);
			}
		} else {
			if (strcmp(name, "PATH") == 0)
				val = formerpath;
			else
				val = getenv(name);
		}
		/* at last, we have something to insert */
		if (val)
			addnode(env, name, val);
	}
}

char **
prepenv(const struct rule *rule, const struct passwd *mypw,
    const struct passwd *targpw)
{
	struct env *env;

	env = createenv(rule, mypw, targpw);
	if (rule->envlist)
		fillenv(env, rule->envlist);

	return flattenenv(env);
}
