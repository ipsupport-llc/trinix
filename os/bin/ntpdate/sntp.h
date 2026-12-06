#ifndef SNTP_H
#define SNTP_H

#define SNTP_PACKET 48

/* Unix timestamps and offsets are signed milliseconds. The caller supplies
 * two random bytes to vary the low fraction bits in each request. */
void sntp_request(unsigned char *packet, long long sent, const unsigned char *nonce);
int sntp_offset(const unsigned char *reply, long len, const unsigned char *request,
                long long sent, long long received, long long *offset);

#endif
