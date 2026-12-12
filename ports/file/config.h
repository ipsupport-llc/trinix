#ifndef TRINIX_FILE_CONFIG_H
#define TRINIX_FILE_CONFIG_H

#ifdef __trivm__
#pragma trc byte_char
#pragma trc int32
#endif

#define PACKAGE "file"
#define PACKAGE_NAME "file"
#define PACKAGE_TARNAME "file"
#define PACKAGE_VERSION "5.48"
#define PACKAGE_STRING "file 5.48"
#define PACKAGE_BUGREPORT "christos@astron.com"
#define PACKAGE_URL "https://www.darwinsys.com/file/"
#define VERSION "5.48"
#define MAGIC "/pkg/share/misc/magic"   /* the package's; not in the base (1.9 MB, of no use without file) */

#ifndef __trivm__
#define BUILTIN_ELF 1
#define ELFCORE 1
#endif
#define HAVE_ASPRINTF 1
#define HAVE_DPRINTF 1
#define HAVE_ERR_H 1
#define HAVE_FCNTL_H 1
#define HAVE_GETLINE 1
#define HAVE_GETOPT_H 1
#define HAVE_GETOPT_LONG 1
#define HAVE_STRUCT_OPTION 1
#define HAVE_GMTIME_R 1
#define HAVE_INTPTR_T 1
#define HAVE_INTTYPES_H 1
#define HAVE_LIMITS_H 1
#define HAVE_LOCALTIME_R 1
#define HAVE_MKSTEMP 1
#define HAVE_MEMMEM 1
#define HAVE_SPAWN_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_STRLCAT 1
#define HAVE_STRLCPY 1
#define HAVE_STRNDUP 1
#define HAVE_STRTOF 1
#define HAVE_STRUCT_STAT_ST_RDEV 1
#define HAVE_STRUCT_TM_TM_GMTOFF 1
#define HAVE_STRUCT_TM_TM_ZONE 1
#define HAVE_SYS_PARAM_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_SYSMACROS_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_WAIT_H 1
#define HAVE_TM_ISDST 1
#define HAVE_TM_ZONE 1
#define HAVE_TZNAME 1
#define HAVE_UINTPTR_T 1
#define HAVE_UNISTD_H 1
#define HAVE_UTIME 1
#define HAVE_UTIMES 1
#define HAVE_UTIME_H 1
#define HAVE_VASPRINTF 1
#define HAVE_VISIBILITY 0
#define STDC_HEADERS 1
#define TM_IN_SYS_TIME 1

/* Compression helpers, seccomp, Landlock, xlocale and threads are off. */

#endif
