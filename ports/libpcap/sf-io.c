/* sf-io.c - savefiles as octet streams on every machine.
 *
 * On a byte machine this is ordinary stdio. On trivm unsigned char
 * arrays hold one octet in each tryte, so ordinary stdio is the same
 * stream there too; tfs getb/putb move it to and from the host. The
 * UTF-8-ish byte view of <tbytes.h> is not used: it is not injective
 * for arbitrary binary data (a raw byte and a two-byte sequence can
 * decode to the same tryte), which pcap magic already shows.
 */
#include <config.h>

#include <stdio.h>

#include "sf-io.h"

size_t pcapint_sf_read(void *buf, size_t n, FILE *fp)
{
    return fread(buf, 1, n, fp);
}

size_t pcapint_sf_write(const void *buf, size_t n, FILE *fp)
{
    return fwrite(buf, 1, n, fp);
}

void pcapint_sf_close(FILE *fp)
{
    (void)fp;
}
