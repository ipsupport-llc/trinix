/*	$OpenBSD: exec.c,v 1.23 2016/03/13 18:34:20 guenther Exp $ */
/*-
 * Copyright (c) 1991, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "compat.h"

static int
exec_candidate(char *path, char **argv, char **envp)
{
	execve(path, argv, envp);
	if (errno == ENOEXEC) {
		int argc = 0;
		while (argv[argc])
			argc++;
		char **args = reallocarray(NULL, argc + 2, sizeof(*args));
		if (!args)
			return -1;
		args[0] = "sh";
		args[1] = path;
		memcpy(args + 2, argv + 1, argc * sizeof(*args));
		execve("/bin/sh", args, envp);
		int error = errno;
		free(args);
		errno = error;
	}
	return -1;
}

int
execvpe(const char *name, char **argv, char **envp)
{
	char buf[PATH_MAX];
	int error = ENOENT;

	if (!name || !*name) {
		errno = ENOENT;
		return -1;
	}
	if (strchr(name, '/'))
		return exec_candidate((char *)name, argv, envp);

	const char *path = getenv("PATH");
	if (!path)
		path = "/bin:/usr/bin";
	size_t len = strlen(name);
	for (;;) {
		const char *end = strchr(path, ':');
		size_t n = end ? end - path : strlen(path);
		const char *dir = n ? path : ".";
		if (!n)
			n = 1;
		if (n + len + 2 <= sizeof(buf)) {
			memcpy(buf, dir, n);
			buf[n] = '/';
			memcpy(buf + n + 1, name, len + 1);
			exec_candidate(buf, argv, envp);
			if (errno == EACCES)
				error = EACCES;
			else if (errno != ENOENT && errno != ENOTDIR)
				return -1;
		}
		if (!end)
			break;
		path = end + 1;
	}
	errno = error;
	return -1;
}
