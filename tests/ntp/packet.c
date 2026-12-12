/* Host unit test for the very same encoder and decoder used in trinix. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sntp.h"

int main(void)
{
    unsigned char request[SNTP_PACKET], reply[SNTP_PACKET] = {0};
    const unsigned char nonce[2] = {0x12, 0x34};
    long long offset;
    sntp_request(request, 250, nonce);
    const unsigned char stamp[8] = {0x83, 0xaa, 0x7e, 0x80, 0x40, 0, 0x12, 0x34};
    assert(request[0] == 0x23 && memcmp(request + 40, stamp, 8) == 0);
    for (int i = 1; i < 40; i++) assert(request[i] == 0);

    reply[0] = 0x24;
    reply[1] = 1;
    memcpy(reply + 24, stamp, 8);
    /* T2 = 2036-02-07 06:28:15.750, T3 = 06:28:16.250.
     * The server's clock crosses into era 1 between receive and send. */
    memset(reply + 32, 0xff, 4);
    reply[36] = 0xc0;
    reply[44] = 0x40;
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) == 0);
    assert(offset == 2085978495250LL);

    assert(sntp_offset(reply, 47, request, 250, 1250, &offset) < 0);
    assert(sntp_offset(reply, sizeof reply, request, 250, 500, &offset) < 0);
    reply[24] ^= 1;
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) < 0);
    reply[24] ^= 1;
    reply[0] = 0xe4;
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) < 0);
    reply[0] = 0x23;
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) < 0);
    reply[0] = 0x1c;
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) < 0);
    reply[0] = 0x24;
    reply[1] = 0;                         /* kiss of death */
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) < 0);
    reply[1] = 16;
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) < 0);
    reply[1] = 1;
    reply[44] = 0;                        /* zero transmit timestamp */
    assert(sntp_offset(reply, sizeof reply, request, 250, 1250, &offset) < 0);

    /* The first reply is valid again. A clock ahead of the server
     * reports a negative offset. */
    reply[44] = 0x40;
    assert(sntp_offset(reply, sizeof reply, request, 2085978496000LL,
                       2085978497000LL, &offset) == 0);
    assert(offset == -500);
    puts("ok   SNTP encoding, validation, signed offset and era rollover");
}
