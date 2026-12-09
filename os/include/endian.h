#ifndef _ENDIAN_H
#define _ENDIAN_H
/* byte order (glibc's and the BSDs' <endian.h>): riscv64 and x86-64
 * are little endian, and these convert to and from big (network) and little
 * endian. trivm has no bytes: its octets are a value's base-256 digits
 * from the most significant, so host order is network order there and
 * every conversion is the identity (docs/NET.md "Byte order"). */
#include <stdint.h>
#define LITTLE_ENDIAN 1234
#define BIG_ENDIAN 4321
#define PDP_ENDIAN 3412
#define __LITTLE_ENDIAN LITTLE_ENDIAN
#define __BIG_ENDIAN BIG_ENDIAN
#define __PDP_ENDIAN PDP_ENDIAN
#if defined(__riscv) || defined(__x86_64__)
#define BYTE_ORDER LITTLE_ENDIAN
static inline uint16_t __bswap16(uint16_t x) { return (uint16_t)(x << 8 | x >> 8); }
static inline uint32_t __bswap32(uint32_t x)
{
    return x << 24 | (x & 0xff00U) << 8 | (x >> 8 & 0xff00U) | x >> 24;
}
static inline uint64_t __bswap64(uint64_t x)
{
    return (uint64_t)__bswap32((uint32_t)x) << 32 | __bswap32((uint32_t)(x >> 32));
}
#define htobe16(x) __bswap16(x)
#define htobe32(x) __bswap32(x)
#define htobe64(x) __bswap64(x)
#define be16toh(x) __bswap16(x)
#define be32toh(x) __bswap32(x)
#define be64toh(x) __bswap64(x)
#define htole16(x) ((uint16_t)(x))
#define htole32(x) ((uint32_t)(x))
#define htole64(x) ((uint64_t)(x))
#define le16toh(x) ((uint16_t)(x))
#define le32toh(x) ((uint32_t)(x))
#define le64toh(x) ((uint64_t)(x))
#else
#define BYTE_ORDER BIG_ENDIAN
#define htobe16(x) ((uint16_t)(x))
#define htobe32(x) ((uint32_t)(x))
#define htobe64(x) ((uint64_t)(x))
#define be16toh(x) ((uint16_t)(x))
#define be32toh(x) ((uint32_t)(x))
#define be64toh(x) ((uint64_t)(x))
#define htole16(x) ((uint16_t)(x))
#define htole32(x) ((uint32_t)(x))
#define htole64(x) ((uint64_t)(x))
#define le16toh(x) ((uint16_t)(x))
#define le32toh(x) ((uint32_t)(x))
#define le64toh(x) ((uint64_t)(x))
#endif
#define __BYTE_ORDER BYTE_ORDER
#endif
