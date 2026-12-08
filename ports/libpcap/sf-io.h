/* sf-io.h - savefiles as octet streams on every machine (TRINIX.md). */
#ifndef SF_IO_H
#define SF_IO_H

#include <stdio.h>

size_t pcapint_sf_read(void *buf, size_t n, FILE *fp);
size_t pcapint_sf_write(const void *buf, size_t n, FILE *fp);
void pcapint_sf_close(FILE *fp);

#endif
