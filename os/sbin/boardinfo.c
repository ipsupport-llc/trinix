/* boardinfo - what the board's EEPROM says about it (boardinfo(8)).
 *
 * The VisionFive 2 keeps a record at 0x50 on its I2C5 (/dev/i2c5): the
 * header "SFVF" with its format version, atom count and length, then
 * atom 1 (vendor: a UUID, the vendor string, the product string
 * VF7110A1-YYWW-DdddEeee-SSSSSSSS) and atom 4 (StarFive's: PCB and BOM
 * revisions, the two Ethernet MAC addresses), each with a CRC-16 over
 * its header and data. Packed, little-endian, as U-Boot's
 * board/starfive/visionfive2/visionfive2-i2c-eeprom.c writes it.
 *
 *   boardinfo       the record, decoded
 *   boardinfo -x    the record's 256 bytes in hexadecimal too */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/i2c.h>

#define ATOM1 12                        /* after the header */
#define ATOM1_LEN (8 + 16 + 2 + 2 + 1 + 1 + 32 + 32 + 2)
#define ATOM4 (ATOM1 + ATOM1_LEN)
#define ATOM4_LEN (8 + 2 + 1 + 1 + 6 + 6 + 1 + 1 + 2)

static unsigned char e[256];

static long le16(int off) { return e[off] | e[off + 1] << 8; }
static long le32(int off) { return le16(off) | le16(off + 2) << 16; }

/* CRC-16 (polynomial 0x8005 reflected, from 0), U-Boot's crc16() */
static long crc16(int off, int len)
{
    long crc = 0;
    for (int i = 0; i < len; i++) {
        crc ^= e[off + i];
        for (int k = 0; k < 8; k++) crc = crc & 1 ? (crc >> 1) ^ 0xa001 : crc >> 1;
    }
    return crc;
}

static const char *atom_ok(int off, int len)
{
    return crc16(off, len - 2) == le16(off + len - 2) ? "ok" : "BAD";
}

static void mac(const char *name, int off)
{
    printf("%-10s %02x:%02x:%02x:%02x:%02x:%02x\n", name, e[off], e[off + 1], e[off + 2],
           e[off + 3], e[off + 4], e[off + 5]);
}

int main(int argc, char **argv)
{
    int hex = argc == 2 && !strcmp(argv[1], "-x");
    if (argc > 2 || (argc == 2 && !hex)) {
        fprintf(stderr, "usage: boardinfo [-x]\n");
        return 2;
    }
    int fd = open("/dev/i2c5", O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "boardinfo: /dev/i2c5: %s (not a VisionFive 2?)\n", strerror(errno));
        return 1;
    }
    unsigned char reg = 0;
    struct i2c_xfer x;
    x.addr = 0x50;
    x.wlen = 1;
    x.wbuf = (long)&reg;
    x.rlen = sizeof e;
    x.rbuf = (long)e;
    if (ioctl(fd, I2C_XFER, &x) < 0) {
        fprintf(stderr, "boardinfo: the EEPROM at 0x50: %s\n", strerror(errno));
        return 1;
    }
    if (hex)
        for (int i = 0; i < (int)sizeof e; i++) printf("%02x%s", e[i], i % 16 == 15 ? "\n" : " ");
    if (memcmp(e, "SFVF", 4)) {
        fprintf(stderr, "boardinfo: no SFVF record in the EEPROM\n");
        return 1;
    }
    char vendor[33], product[33];
    int vs = e[ATOM1 + 8 + 20], ps = e[ATOM1 + 8 + 21];
    snprintf(vendor, sizeof vendor, "%.*s", vs > 32 ? 32 : vs, (char *)e + ATOM1 + 8 + 22);
    snprintf(product, sizeof product, "%.*s", ps > 32 ? 32 : ps, (char *)e + ATOM1 + 8 + 54);
    printf("%-10s version %d, %ld atoms, %ld bytes\n", "record", e[4], le16(6), le32(8));
    printf("%-10s %s\n", "vendor", vendor);
    printf("%-10s %s (crc %s)\n", "product", product, atom_ok(ATOM1, ATOM1_LEN));
    /* VF7110A1-YYWW-DdddEeee-SSSSSSSS: made in week WW of 20YY, DDR in
     * GB as the second byte of Dddd... (U-Boot's get_ddr_size), the serial */
    if (strlen(product) >= 31 && product[8] == '-' && product[13] == '-' && product[22] == '-') {
        unsigned long mem = 0;
        for (int i = 14; i < 22; i++) {
            int c = product[i];
            mem = mem * 16 + (unsigned long)(c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0);
        }
        printf("%-10s %.8s\n", "serial", product + 23);
        printf("%-10s 20%.2s, week %.2s\n", "made", product + 9, product + 11);
        printf("%-10s %lu GB\n", "memory", mem >> 16 & 0xff);
    }
    if (le16(ATOM4) == 4) {
        int d = ATOM4 + 8;
        printf("%-10s PCB 0x%02x, BOM %c (crc %s)\n", "revision", e[d + 2], e[d + 3] >= 32 ? e[d + 3] : '?',
               atom_ok(ATOM4, ATOM4_LEN));
        mac("eth0 MAC", d + 4);
        mac("eth1 MAC", d + 10);
    }
    return 0;
}
