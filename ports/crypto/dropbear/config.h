/* config.h - trinix stand-in for the header dropbear's configure writes.
 *
 * Shared by the crypto port (which only needs the first three, for
 * options.h) and the dropbear port (ports/dropbear/TRINIX.md). An
 * undefined HAVE_ makes dropbear use its own fallback (compat.c,
 * fake-rfc2553.c). */
#ifndef TRINIX_DROPBEAR_CONFIG_H
#define TRINIX_DROPBEAR_CONFIG_H

#define LOCALOPTIONS_H_EXISTS 1    /* trinix's localoptions.h */
#define HAVE_CRYPT 1               /* libc crypt(): SHA-512-crypt */
#define BUNDLED_LIBTOM 1

/* left out: compression (no zlib in libc), PAM, utmp/wtmp/lastlog */
#define DISABLE_ZLIB 1
#define DISABLE_PAM 1
#define DISABLE_LASTLOG 1
#define DISABLE_UTMP 1
#define DISABLE_WTMP 1
#define DISABLE_WTMPX 1
#define DISABLE_PUTUTLINE 1

/* login records: libc's utmpx (<utmpx.h>, docs/OS.md "Login records"),
 * written by loginrec.c when a pty session starts and ends, read by who */
#define HAVE_UTMPX_H 1
#define HAVE_SETUTXENT 1
#define HAVE_PUTUTXLINE 1
#define HAVE_ENDUTXENT 1
#define HAVE_STRUCT_UTMPX_UT_ID 1
#define HAVE_STRUCT_UTMPX_UT_TV 1
#define HAVE_STRUCT_UTMPX_UT_HOST 1

/* headers trinix has */
#define HAVE_ENDIAN_H 1
#define HAVE_DECL_HTOLE64 1   /* <endian.h>'s htole64 and the rest, as glibc's */
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_NETDB_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_NETINET_TCP_H 1
#define HAVE_LIBGEN_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_UIO_H 1
#define HAVE_SYS_WAIT_H 1
#define HAVE_UNISTD_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STDIO_H 1
#define HAVE_PATHS_H 1
#define HAVE_PTY_H 1
#define STDC_HEADERS 1

/* types */
#define HAVE_UINT8_T 1
#define HAVE_UINT16_T 1
#define HAVE_UINT32_T 1
#define HAVE_U_INT8_T 1
#define HAVE_U_INT16_T 1
#define HAVE_U_INT32_T 1
#define HAVE_STRUCT_ADDRINFO 1
#define HAVE_STRUCT_SOCKADDR_STORAGE 1
#define HAVE_STRUCT_IN6_ADDR 1
#define HAVE_STRUCT_SOCKADDR_IN6 1

/* functions */
#define HAVE_BASENAME 1
#define HAVE_CLEARENV 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_DAEMON 1
#define HAVE_FCHMOD 1
#define HAVE_FORK 1
#define HAVE_FREEADDRINFO 1
#define HAVE_GAI_STRERROR 1
#define HAVE_GETADDRINFO 1
#define HAVE_GETNAMEINFO 1
#define HAVE_GETPASS 1
#define HAVE_OPENPTY 1
#define HAVE_PUTENV 1

#endif
