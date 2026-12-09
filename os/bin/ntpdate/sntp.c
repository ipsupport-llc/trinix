/* RFC 4330 unicast packet encoding and clock offset calculation. */
#include <string.h>
#include "sntp.h"

#define NTP_EPOCH 2208988800L
#define NTP_ERA 4294967296L
#define ERA_PIVOT 1577836800L   /* 2020-01-01, for clocks still near 1970 */

static long read32(const unsigned char *p)
{
    return ((p[0] * 256L + p[1]) * 256 + p[2]) * 256 + p[3];
}

static void write32(unsigned char *p, long value)
{
    for (int i = 3; i >= 0; i--) {
        p[i] = value % 256;
        value /= 256;
    }
}

/* Pick the era whose date is nearest the pivot. Use a recent pivot even
 * when a machine has no RTC, so it can bootstrap after the 2036 rollover. */
static long long decode(const unsigned char *p, long long pivot)
{
    long delta = (read32(p) - NTP_EPOCH - (long)(pivot % NTP_ERA)) % NTP_ERA;
    if (delta < -NTP_ERA / 2) delta += NTP_ERA;
    if (delta >= NTP_ERA / 2) delta -= NTP_ERA;
    return (pivot + delta) * 1000 + read32(p + 4) * 1000LL / NTP_ERA;
}

void sntp_request(unsigned char *packet, long long sent, const unsigned char *nonce)
{
    long sec = (long)(sent / 1000 % NTP_ERA), ms = (long)(sent % 1000);
    if (ms < 0) { sec--; ms += 1000; }
    long stamp = (sec + NTP_EPOCH) % NTP_ERA;
    if (stamp < 0) stamp += NTP_ERA;
    memset(packet, 0, SNTP_PACKET);
    packet[0] = 4 * 8 + 3;              /* version 4, client mode */
    write32(packet + 40, stamp);
    write32(packet + 44, (long)(ms * (long long)NTP_ERA / 1000));
    packet[46] = nonce[0];
    packet[47] = nonce[1];
    if (!read32(packet + 40) && !read32(packet + 44)) packet[47] = 1;
}

static int zero_stamp(const unsigned char *p)
{
    return !read32(p) && !read32(p + 4);
}

int sntp_offset(const unsigned char *reply, long len, const unsigned char *request,
                long long sent, long long received, long long *offset)
{
    if (len < SNTP_PACKET || reply[0] / 64 == 3 ||
        reply[0] / 8 % 8 != 4 || reply[0] % 8 != 4 ||
        !reply[1] || reply[1] > 15 || memcmp(reply + 24, request + 40, 8) ||
        zero_stamp(reply + 32) || zero_stamp(reply + 40)) return -1;
    long long pivot = sent / 1000;
    if (pivot < ERA_PIVOT) pivot = ERA_PIVOT;
    long long t3 = decode(reply + 40, pivot);
    long long t2 = decode(reply + 32, t3 / 1000);
    if (t3 < t2 || t3 - t2 > received - sent + 2) return -1;
    *offset = ((t2 - sent) + (t3 - received)) / 2;
    return 0;
}
