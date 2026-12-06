/*	$OpenBSD: explicit_bzero.c,v 1.2 2014/06/10 04:17:37 deraadt Exp $ */
/*
 * Public domain.
 * Written by Matthew Dempsky.
 */

#include "compat.h"

void
explicit_bzero(void *buf, size_t len)
{
	volatile char *p = buf;
	while (len-- > 0)
		*p++ = 0;
}
