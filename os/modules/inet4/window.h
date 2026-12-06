/* SYN options and window fields shared by inet4 and the gateway. */
#ifndef TCP_WINDOW_H
#define TCP_WINDOW_H

#define TCP_WS_SHIFT 1
#define TCP_WS_BUF 131072

static int tcp_syn_opts(const unsigned char *p, int hl, int max_mss, int *scale)
{
    int mss = 536;
    *scale = -1;
    for (int i = 20; i < hl;) {
        int kind = p[i];
        if (!kind) break;
        if (kind == 1) { i++; continue; }
        if (i + 1 >= hl) break;
        int len = p[i + 1];
        if (len < 2 || len > hl - i) break;
        if (kind == 2 && len == 4) {
            mss = get16(p + i + 2);
            if (mss < 64) mss = 64;
            if (mss > max_mss) mss = max_mss;
        }
        if (kind == 3 && len == 3 && *scale < 0)
            *scale = p[i + 2] > 14 ? 14 : p[i + 2];
        i += len;
    }
    return mss;
}

static void tcp_write_ws(unsigned char *p)
{
    p[0] = 1;                          /* NOP, then the three-byte option */
    p[1] = 3;
    p[2] = 3;
    p[3] = TCP_WS_SHIFT;
}

static long tcp_win_encode(long free, int shift, int syn)
{
    long field = free / (1L << (syn ? 0 : shift));
    return field > 65535 ? 65535 : field;
}

static long tcp_win_decode(long field, int shift, int syn)
{
    return field * (1L << (syn ? 0 : shift));
}

#endif
