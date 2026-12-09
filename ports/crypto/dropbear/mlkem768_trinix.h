/* libcrux helpers for trc. */
static inline uint32_t mlkem_popcount8(uint8_t x)
{
    uint32_t bits = x;
    bits -= (bits >> 1) & 0x55;
    bits = (bits & 0x33) + ((bits >> 2) & 0x33);
    return (bits + (bits >> 4)) & 0x0f;
}

#ifdef __trivm__
/* A trivm short has a signed range wider than binary 16 bits. */
static inline int32_t mlkem_signed16(int32_t x)
{
    return ((x & 0xffff) ^ 0x8000) - 0x8000;
}
#endif
