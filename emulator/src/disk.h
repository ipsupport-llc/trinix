/* disk.h - the disk image's life, shared by both machines (disk.c) */
#ifndef DISK_H
#define DISK_H

#include <stdio.h>

FILE *disk_open(const char *path);      /* the image, for reading and writing; NULL: cannot */
int   disk_flush(FILE *f, const char *why);   /* onto the host's disk: 0 ok, -1 no image, -2 the host's flush failed */
void  disk_written(void);               /* a sector was written: the next flush has work */
void  disk_close(FILE *f);              /* flushed ("halt"), then closed */

#endif
