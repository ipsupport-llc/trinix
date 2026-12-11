/* config.h for tcpdump on trinix, written by hand (configure does not
 * run here). The optional crypto and SMI libraries are off. */
#ifndef TCPDUMP_CONFIG_H
#define TCPDUMP_CONFIG_H
#include <stddef.h>
#include <stdio.h>
#define TCPDUMP_CONFIG_H_ 1

#ifndef restrict
#define restrict
#endif

#ifdef __trivm__
#pragma trc byte_char
#pragma trc int32
#endif

#define PACKAGE_VERSION "4.99.7"
#define HAVE_NETINET_IN_H 1
#define HAVE_PCAP_PCAP_INTTYPES_H 1
#define HAVE_ARPA_INET_H 1
#define HAVE_NET_IF_H 1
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
#define HAVE_FCNTL_H 1
#define HAVE_ERRNO_H 1
#define HAVE_LIMITS_H 1
#define HAVE_SIGNAL_H 1
#define HAVE_SNPRINTF 1
#define HAVE_VSNPRINTF 1
#define HAVE_STRERROR 1
#define HAVE_STRDUP 1
#define HAVE_STRNLEN 1
#define HAVE_INET_ATON 1
#define HAVE_INET_NTOP 1
#define HAVE_INET_PTON 1
#define HAVE_GETADDRINFO 1
#define HAVE_GETNAMEINFO 1
#define HAVE_FSEEKO 1
#define HAVE_FORK 1
#define HAVE_VFORK 1
#define HAVE_SETSID 1
#define HAVE_GETOPT 1

/* missing/ supplies these */
/* #undef HAVE_STRLCAT */
/* #undef HAVE_STRLCPY */
/* #undef HAVE_STRSEP */
/* #undef HAVE_GETOPT_LONG */
/* #undef HAVE_GETSERVENT */

/* no libcrypto (ESP decryption) and no libsmi (SNMP) */
/* #undef HAVE_LIBCRYPTO */
/* #undef HAVE_LIBSMI */
/* #undef HAVE_SMI_VERSION_STRING */
/* #undef USE_LIBSMI */
/* #undef USE_ETHER_NTOHOST */
/* #undef HAVE_CAP_NG */
/* #undef HAVE_CASPER */

#define HAVE_PCAP_DUMP_FTELL 1
#define HAVE_PCAP_DUMP_FLUSH 1
#define HAVE_PCAP_SET_TSTAMP_PRECISION 1
#define HAVE_PCAP_SETDIRECTION 1
#define HAVE_PCAP_FINDALLDEVS 1
#define HAVE_PCAP_CREATE 1
#define HAVE_PCAP_SET_TSTAMP_TYPE 1
#define HAVE_PCAP_LIST_TSTAMP_TYPES 1
#define HAVE_PCAP_TSTAMP_TYPE_VAL_TO_NAME 1
#define HAVE_PCAP_SETIMMEDIATE_MODE 1
#define HAVE_PCAP_SETNONBLOCK 1
#define HAVE_PCAP_GETNONBLOCK 1
#define HAVE_PCAP_BREAKLOOP 1
#define HAVE_PCAP_FILE 1
#define HAVE_PCAP_DUMP_FILE 1
#define HAVE_PCAP_DUMP_FOPEN 1
#define HAVE_PCAP_OPEN_DEAD_WITH_TSTAMP_PRECISION 1
#define HAVE_PCAP_OPEN_OFFLINE_WITH_TSTAMP_PRECISION 1
#define HAVE_PCAP_LIB_VERSION 1
#define HAVE_PCAP_DATALINK_NAME_TO_VAL 1
#define HAVE_PCAP_DATALINK_VAL_TO_NAME 1
#define HAVE_PCAP_DATALINK_VAL_TO_DESCRIPTION 1
#define HAVE_PCAP_FREE_DATALINKS 1
#define HAVE_PCAP_LIST_DATALINKS 1
#define HAVE_PCAP_SET_PROTO_DEBUG 1

#ifndef IF_NAMESIZE
#define IF_NAMESIZE IFNAMSIZ
#endif
#ifndef IPPROTO_NONE
#define IPPROTO_NONE 59
#endif
#ifndef _MAX_PATH
#define _MAX_PATH 256
#endif
#endif
