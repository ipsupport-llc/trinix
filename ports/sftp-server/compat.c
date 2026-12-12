/* Trinix support for the OpenSSH buffer helpers. */
#include "includes.h"

void
explicit_bzero(void *buf, size_t len)
{
	volatile char *p = buf;

	while (len-- > 0)
		*p++ = 0;
}
