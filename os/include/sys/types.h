#ifndef _SYS_TYPES_H
#define _SYS_TYPES_H
#include <stddef.h>
typedef long ssize_t;
typedef long off_t;
typedef long mode_t;
typedef long uid_t;
typedef long gid_t;
typedef long pid_t;
typedef long dev_t;
typedef long ino_t;
typedef long nlink_t;
typedef long blksize_t;
typedef long blkcnt_t;
typedef long time_t;
typedef long clock_t;
typedef long id_t;
typedef long useconds_t;
typedef long suseconds_t;
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
#include <stdint.h>
typedef uint8_t u_int8_t;               /* the BSDs' and glibc's */
typedef uint16_t u_int16_t;
typedef uint32_t u_int32_t;
typedef uint64_t u_int64_t;
typedef unsigned short ushort;          /* System V's, in glibc and the BSDs too */
typedef unsigned int uint;
typedef unsigned long ulong;
#endif
