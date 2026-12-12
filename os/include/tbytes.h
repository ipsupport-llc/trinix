#ifndef _TBYTES_H
#define _TBYTES_H
/* tbytes.h - the byte view of a tryte file, for byte formats (gzip,
 * bzip2) and for exchanging files with binary machines.
 *
 * A tryte v >= 0 is the UTF-8 encoding of v (1-3 bytes), so a text file
 * reads as the same UTF-8 a binary machine would have. A tryte v < 0 is
 * the 4-byte UTF-8 encoding of 0x10000 - v (U+10001..U+12671, never a
 * tryte otherwise). Decoding takes such sequences back; a byte that
 * starts no valid sequence becomes a tryte of its own value, so any
 * byte stream decodes to something. On a byte machine (riscv64) a file
 * is bytes already and all of this is the identity. */
#include <stdio.h>

struct tbstate { unsigned char b[4]; int n; };   /* a sequence cut short */

int tb_encode(long t, unsigned char *b);          /* 1..4 bytes */
/* 1..4 bytes consumed, 0 for a partial sequence, -1 for an invalid lead */
int tb_decode(const unsigned char *b, int n, long *t);
/* trytes from f as up to n bytes (0 at end of file) */
long tb_read(FILE *f, unsigned char *buf, long n, struct tbstate *s);
/* bytes to trytes on f; tb_flush ends the stream (a cut sequence is
 * written byte by byte) */
long tb_write(FILE *f, const unsigned char *buf, long n, struct tbstate *s);
int tb_flush(FILE *f, struct tbstate *s);
#endif
