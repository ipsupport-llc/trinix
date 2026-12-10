/*
 * iperf, Copyright (c) 2014-2017, The Regents of the University of
 * California, through Lawrence Berkeley National Laboratory (subject
 * to receipt of any required approvals from the U.S. Dept. of
 * Energy).  All rights reserved.
 *
 * If you have questions about your rights to use or distribute this
 * software, please contact Berkeley Lab's Technology Transfer
 * Department at TTD@lbl.gov.
 *
 * NOTICE.  This software is owned by the U.S. Department of Energy.
 * As such, the U.S. Government has been granted for itself and others
 * acting on its behalf a paid-up, nonexclusive, irrevocable,
 * worldwide license in the Software to reproduce, prepare derivative
 * works, and perform publicly and display publicly.  Beginning five
 * (5) years after the date permission to assert copyright is obtained
 * from the U.S. Department of Energy, and subject to any subsequent
 * five (5) year renewals, the U.S. Government is granted for itself
 * and others acting on its behalf a paid-up, nonexclusive,
 * irrevocable, worldwide license in the Software to reproduce,
 * prepare derivative works, distribute copies to the public, perform
 * publicly and display publicly, and to permit others to do so.
 *
 * This code is distributed under a BSD style license, see the LICENSE
 * file for complete information.
 */
#ifndef __IPERF_UTIL_H
#define __IPERF_UTIL_H

#include "iperf_config.h"
#include "cjson.h"
#include <sys/select.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* trinix: a uint32_t's or uint64_t's octets as a byte machine has them
 * in memory, to and from a buffer that goes over the network
 * (TRINIX.md). On trivm an integer is not octets in memory: a uint32_t
 * is one 27-trit word, and its octets are its base-256 digits from the
 * most significant, big endian as htonl() leaves them (the identity
 * there). A socket carries one octet per char on every machine. */
static inline void iperf_put32(char *p, uint32_t v)
{
#ifdef __trivm__
    int i;
    for (i = 3; i >= 0; i--, v >>= 8)
        p[i] = (char)(v & 0xff);
#else
    memcpy(p, &v, 4);
#endif
}

static inline uint32_t iperf_get32(const char *p)
{
#ifdef __trivm__
    uint32_t v = 0;
    int i;
    for (i = 0; i < 4; i++)
        v = v << 8 | ((unsigned char)p[i] & 0xff);
    return v;
#else
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
#endif
}

static inline void iperf_put64(char *p, uint64_t v)
{
#ifdef __trivm__
    iperf_put32(p, (uint32_t)(v >> 32));
    iperf_put32(p + 4, (uint32_t)(v & 0xffffffffU));
#else
    memcpy(p, &v, 8);
#endif
}

static inline uint64_t iperf_get64(const char *p)
{
#ifdef __trivm__
    return (uint64_t)iperf_get32(p) << 32 | iperf_get32(p + 4);
#else
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
#endif
}

/* trinix: a state octet read from the control connection as the signed
 * char it was sent as; on trivm a char holds the octet's value, 0 to
 * 255, so ACCESS_DENIED (-1) arrives as 255 */
static inline signed char iperf_state_octet(signed char c)
{
#ifdef __trivm__
    if (c > 127)
        c = (signed char)(c - 256);
#endif
    return c;
}

int readentropy(void *out, size_t outsize);

void fill_with_repeating_pattern(void *out, size_t outsize);

void make_cookie(char *);

int is_closed(int);

double timeval_to_double(struct timeval *tv);

int timeval_equals(struct timeval *tv0, struct timeval *tv1);

double timeval_diff(struct timeval *tv0, struct timeval *tv1);

void cpu_util(double pcpu[3]);

const char* get_system_info(void);

const char* get_optional_features(void);

cJSON* iperf_json_printf(const char *format, ...);
cJSON * iperf_cJSON_GetObjectItemType(cJSON * j_p, char * item_string, int expected_type);

void iperf_dump_fdset(FILE *fp, const char *str, int nfds, fd_set *fds);

#ifndef HAVE_DAEMON
extern int daemon(int nochdir, int noclose);
#endif /* HAVE_DAEMON */

#ifndef HAVE_GETLINE
ssize_t getline(char **buf, size_t *bufsiz, FILE *fp);
#endif /* HAVE_GETLINE */

char * state_to_text(signed char state);

#endif
