/* config.h for libpcap on trinix, written by hand (configure does not
 * run here). Optional capture backends and hardware-specific mechanisms
 * are off; the backend is BPF (pcap-bpf.c). */
#ifndef LIBPCAP_CONFIG_H
#define LIBPCAP_CONFIG_H
#include <stddef.h>
#include <stdio.h>

#ifndef restrict
#define restrict
#endif

#ifdef __trivm__
#pragma trc byte_char
#pragma trc int32
#endif

#define HAVE_NET_BPF_H 1
#define HAVE_GETIFADDRS 1
#define HAVE_IFADDRS_H 1
#define HAVE_NET_IF_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_ARPA_INET_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_UNISTD_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_PARAM_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_UTSNAME_H 1
#define HAVE_FCNTL_H 1
#define HAVE_ERRNO_H 1
#define HAVE_LIMITS_H 1
#define HAVE_POLL_H 1
#define HAVE_FSEEKO 1
#define HAVE_SNPRINTF 1
#define HAVE_VSNPRINTF 1
#define HAVE_ASPRINTF 1
#define HAVE_VASPRINTF 1
#define HAVE_SOCKLEN_T 1
#define HAVE_STRERROR 1
#define HAVE_STRDUP 1
#define HAVE_STRNLEN 1
#define HAVE_MEMMOVE 1
#define HAVE_GETTIMEOFDAY 1
#define HAVE_SELECT 1
#define HAVE_POLL 1
#define HAVE_UNAME 1
#define HAVE_INET_ATON 1
#define HAVE_INET_NTOP 1
#define HAVE_INET_PTON 1
#define HAVE_GETADDRINFO 1
#define HAVE_GETNAMEINFO 1

/* libc lacks these; libpcap's copies in missing/ are built */
/* #undef HAVE_STRLCAT */
/* #undef HAVE_STRLCPY */
/* #undef HAVE_STRTOK_R */

/* no optional backends or services: zero-copy BPF, timestamps types,
 * Netmap, DAG, SNF, DLPI, Linux USB/Bluetooth/netfilter, RDMA, DBus,
 * remote capture, OpenSSL and hardware timestamping */
/* #undef HAVE_MACHINE_ATOMIC_H */
/* #undef BIOCSTSTAMP */
/* #undef PCAP_SUPPORT_NETMAP */
/* #undef HAVE_DAG_API */
/* #undef HAVE_SNF_API */
/* #undef HAVE_LIBDLPI */
/* #undef HAVE_LINUX_USBDEVICE_FS_H */
/* #undef ENABLE_REMOTE */
/* #undef HAVE_OPENSSL */

#define PCAP_SUPPORT_IPV6 1
/* #undef PCAP_SUPPORT_NETFILTER */

/* trinix has no sa_len or ifconf; fad-getad.c uses getifaddrs(3) */
/* #undef HAVE_STRUCT_SOCKADDR_SA_LEN */

/* trinix's BPF is FreeBSD-shaped but has no zero-copy, BIOCSTSTAMP or
 * media ioctls. /dev/bpf is a cloning device. */
#define HAVE_CLONING_BPF 1

#ifndef caddr_t
#define caddr_t char *
#endif

#define PACKAGE_VERSION "1.11.1"
#define SIZEOF_TIME_T 8
/* trinix programs are effectively single-threaded here */
#define thread_local
#ifndef IF_NAMESIZE
#define IF_NAMESIZE IFNAMSIZ
#endif
#endif
