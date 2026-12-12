/* Read the firmware's flattened device tree before paging. The supported
 * buses for early devices have identity ranges (QEMU virt and JH7110).
 * Every FDT cell is read as bytes, including 64-bit addresses. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "power.h"

#define FDT_BEGIN 1
#define FDT_END_NODE 2
#define FDT_PROP 3
#define FDT_NOP 4
#define FDT_END 9
#define FDT_DEPTH 24

typedef const unsigned char *bytes;
static bytes blob, structure, struct_end, strings, strings_end, reservations;
static long blob_size;

struct walk {
    bytes p;
    int depth;
    bytes node[FDT_DEPTH];            /* node name, immediately followed by properties */
};

static unsigned long be32(bytes p)
{
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 |
           (unsigned long)p[2] << 8 | p[3];
}

static unsigned long cells(bytes p, int n)
{
    if (n == 2) return be32(p) << 32 | be32(p + 4);
    return n == 1 ? be32(p) : 0;
}

static bytes string_end(bytes p, bytes end)
{
    while (p < end && *p) p++;
    return p < end ? p : 0;
}

static bytes align4(bytes p) { return (bytes)(((unsigned long)p + 3) & ~3UL); }

static int eq(bytes p, const char *s)
{
    if (!p) return 0;
    while (*p && *p == *s) { p++; s++; }
    return *p == *s;
}

static int list_has(bytes p, long n, const char *s)
{
    if (!p) return 0;
    bytes end = p + n;
    while (p < end) {
        bytes nul = string_end(p, end);
        if (!nul) return 0;
        if (eq(p, s)) return 1;
        p = nul + 1;
    }
    return 0;
}

/* Advance one token, keeping each name and value within its block. */
static int token(bytes *at, bytes *name, bytes *val, long *len)
{
    bytes p = *at;
    if (struct_end - p < 4) return 0;
    long tag = be32(p);
    p += 4;
    if (tag == FDT_BEGIN) {
        *name = p;
        bytes nul = string_end(p, struct_end);
        if (!nul) return 0;
        p = align4(nul + 1);
    } else if (tag == FDT_PROP) {
        if (struct_end - p < 8) return 0;
        *len = be32(p);
        long off = be32(p + 4);
        p += 8;
        if (*len > struct_end - p || off >= strings_end - strings) return 0;
        *name = strings + off;
        if (!string_end(*name, strings_end)) return 0;
        *val = p;
        p = align4(p + *len);
    } else if (tag != FDT_END_NODE && tag != FDT_NOP && tag != FDT_END) return 0;
    if (p > struct_end) return 0;
    *at = p;
    return (int)tag;
}

static void walk_start(struct walk *w) { w->p = structure; w->depth = 0; }

/* 1 next node, 0 end of tree, -1 malformed */
static int walk_next(struct walk *w)
{
    bytes name, val;
    long len;
    for (;;) {
        int t = token(&w->p, &name, &val, &len);
        if (t == FDT_BEGIN) {
            if (w->depth == FDT_DEPTH) return -1;
            w->node[w->depth++] = name;
            return 1;
        }
        if (t == FDT_END_NODE) {
            if (!w->depth) return -1;
            w->depth--;
        } else if (t == FDT_END) return w->depth ? -1 : 0;
        else if (!t) return -1;
    }
}

static bytes prop(bytes node, const char *key, long *len)
{
    if (!node) return 0;
    bytes name, val, p = string_end(node, struct_end);
    if (!p) return 0;
    p = align4(p + 1);
    for (;;) {
        int t = token(&p, &name, &val, len);
        if (t == FDT_NOP) continue;
        if (t != FDT_PROP) return 0;
        if (eq(name, key)) return val;
    }
}

static long number(bytes node, const char *key, long fallback)
{
    long n;
    bytes p = prop(node, key, &n);
    return p && (n == 4 || n == 8) ? (long)cells(p, (int)(n / 4)) : fallback;
}

static bytes str(bytes node, const char *key)
{
    long n;
    bytes p = prop(node, key, &n);
    return p && string_end(p, p + n) ? p : 0;
}

static int has(bytes node, const char *key, const char *word)
{
    long n = 0;
    bytes p = prop(node, key, &n);
    return list_has(p, n, word);
}

static int enabled(bytes node)
{
    bytes s = str(node, "status");
    return !s || eq(s, "okay") || eq(s, "ok");
}

/* Find an exact path. A colon terminates stdout-path before its options. */
static bytes at_path(bytes path)
{
    if (!path || *path != '/') return 0;
    struct walk w;
    walk_start(&w);
    while (walk_next(&w) > 0) {
        bytes p = path;
        int i;
        for (i = 1; i < w.depth && *p == '/'; i++) {
            bytes name = w.node[i];
            p++;
            while (*name && *p == *name) { p++; name++; }
            if (*name) break;
        }
        if (i == w.depth && (!*p || *p == ':')) return w.node[i - 1];
    }
    return 0;
}

static bytes console_path(bytes chosen)
{
    bytes p = str(chosen, "stdout-path");
    if (!p || *p == '/') return p;
    bytes aliases = at_path((bytes)"/aliases");
    if (!aliases) return 0;
    char alias[64];
    int i = 0;
    while (*p && *p != ':' && i < (int)sizeof(alias) - 1) alias[i++] = (char)*p++;
    if (*p && *p != ':') return 0;
    alias[i] = 0;
    return str(aliases, alias);
}

/* Locate the reg tuples and their parent-bus widths. */
static bytes reg(struct walk *w, long *n, int *ac, int *sc)
{
    if (w->depth < 2) return 0;
    bytes parent = w->node[w->depth - 2];
    long a = number(parent, "#address-cells", 2), s = number(parent, "#size-cells", 1);
    if (a < 1 || a > 2 || s < 0 || s > 2) return 0;
    *ac = (int)a;
    *sc = (int)s;
    return prop(w->node[w->depth - 1], "reg", n);
}

static long device_reg(struct walk *w, int index, long span)
{
    for (int i = 1; i < w->depth - 1; i++) {
        long n;
        if (!prop(w->node[i], "ranges", &n) || n) return 0;
    }
    long n;
    int a, s;
    bytes p = reg(w, &n, &a, &s);
    if (!p) return 0;
    int width = 4 * (a + s);
    if (n < (index + 1) * width) return 0;
    p += index * width;
    long addr = (long)cells(p, a);
    if (span && (addr <= 0 || addr >= RV_IO_VA || addr % 4 ||
                 addr % RV_MEGAPAGE > RV_MEGAPAGE - span ||
                 cells(p + 4 * a, s) < (unsigned long)span)) return 0;
    return addr;
}

static long device_addr(struct walk *w)
{
    return device_reg(w, 0, 0);
}

static long cpu_id(bytes cpu)
{
    bytes mmu = str(cpu, "mmu-type");
    /* Older StarFive firmware describes the S7 as Sv39 and enables it. */
    if (!enabled(cpu) || has(cpu, "compatible", "sifive,s7") ||
        !eq(str(cpu, "device_type"), "cpu") ||
        !(eq(mmu, "riscv,sv39") || eq(mmu, "riscv,sv48") || eq(mmu, "riscv,sv57"))) return -1;
    return number(cpu, "reg", -1);
}

static int has_sstc(bytes cpu)
{
    long n;
    if (prop(cpu, "riscv,isa-extensions", &n)) return has(cpu, "riscv,isa-extensions", "sstc");
    bytes isa = str(cpu, "riscv,isa");
    if (!isa) return 0;
    for (; *isa; isa++)
        if (*isa == '_' && isa[1] == 's' && isa[2] == 's' && isa[3] == 't' && isa[4] == 'c' &&
            (!isa[5] || isa[5] == '_')) return 1;
    return 0;
}

static void read_cpu(bytes node, int h)
{
    struct rv_cpu_info *cpu = &rv_hw.cpu[h];
    cpu->model = (const char *)str(node, "compatible");
    cpu->isa_base = (const char *)str(node, "riscv,isa-base");
    cpu->isa = (const char *)str(node, "riscv,isa");
    cpu->extensions = (const char *)prop(node, "riscv,isa-extensions", &cpu->extensions_len);
    rv_hw.sstc[h] = has_sstc(node);
}

static long phandle(bytes node) { return number(node, "phandle", number(node, "linux,phandle", 0)); }

/* -1 selects the first supported port and -2 disables an invalid selection. */
static int gmac_option(const char *p)
{
    int port = -1;
    for (; p && *p;) {
        while (*p == ' ' || *p == '\t') p++;
        const char *word = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (p - word >= 5 && word[0] == 'g' && word[1] == 'm' &&
            word[2] == 'a' && word[3] == 'c' && word[4] == '=')
            port = p - word != 6 ? -2 : word[5] == '0' ? 0 : word[5] == '1' ? 1 : -2;
    }
    return port;
}

static int valid_mac(bytes mac)
{
    if (!mac || (mac[0] & 1)) return 0;
    for (int i = 0; i < 6; i++) if (mac[i]) return 1;
    return 0;
}

/* An Ethernet port of the JH7110 (port 0 at 0x16030000, 1 at
 * 0x16040000): RGMII or RMII as phy-mode says, the PHY's address and
 * RGMII delays from its phy-handle node, the MAC address and the MAC
 * interrupt. gmac=N on the command line keeps only port N. */
static void read_gmac(struct walk *w, bytes node, int selected)
{
    if (selected == -2 || !enabled(node) || !(has(node, "compatible", "starfive,jh7110-dwmac") ||
        has(node, "compatible", "starfive,jh7110-eqos-5.20"))) return;
    long base = device_reg(w, 0, 0x1164);
    int port = base == 0x16030000L ? 0 : base == 0x16040000L ? 1 : -1;
    if (port < 0 || (selected >= 0 && port != selected)) return;
    struct rv_gmac *g = &rv_hw.gmac[port];
    bytes mode = str(node, "phy-mode");
    int rmii = eq(mode, "rmii");
    if (!rmii && !(eq(mode, "rgmii-id") || eq(mode, "rgmii") || eq(mode, "rgmii-rxid") || eq(mode, "rgmii-txid")))
        return;

    long phy = number(node, "phy-handle", 0);
    int phy_addr = -1;              /* legacy control tree: find PHY on the wire */
    long rx_ps = -1, tx_ps = -1;
    if (phy) {
        struct walk child = *w;
        while (walk_next(&child) > 0 && child.depth > w->depth &&
               child.node[w->depth - 1] == node) {
            bytes p = child.node[child.depth - 1];
            if (phandle(p) != phy || !enabled(p)) continue;
            long addr = number(p, "reg", -1);
            if (addr >= 0 && addr < 32) phy_addr = (int)addr;
            rx_ps = number(p, "rx-internal-delay-ps", -1);
            tx_ps = number(p, "tx-internal-delay-ps", -1);
            break;
        }
        if (phy_addr < 0) return;
    }

    long n = 0;
    bytes mac = prop(node, "local-mac-address", &n);
    if (n != 6 || !valid_mac(mac)) mac = prop(node, "mac-address", &n);
    int valid = n == 6 && valid_mac(mac);
    for (int i = 0; i < 6; i++) g->mac[i] = valid ? mac[i] : 0;
    g->base = base;
    g->rmii = rmii;
    g->phy = phy_addr;
    g->rx_delay_ps = rx_ps;
    g->tx_delay_ps = tx_ps;
    g->irq = 0;
    g->irq_parent = 0;
    bytes irq = prop(node, "interrupts-extended", &n);
    if (irq && n >= 8) {
        g->irq_parent = be32(irq);
        g->irq = (int)be32(irq + 4);
    } else {
        for (int i = w->depth - 1; i >= 0 && !g->irq_parent; i--)
            g->irq_parent = number(w->node[i], "interrupt-parent", 0);
        /* The first interrupt is macirq on the JH7110. */
        irq = prop(node, "interrupts", &n);
        if (irq && n >= 4) g->irq = (int)be32(irq);
    }
}

static void read_heartbeat(struct walk *w, bytes node)
{
    if (w->depth < 3 || !enabled(node)) return;
    bytes parent = w->node[w->depth - 2];
    if (!enabled(parent) || !has(parent, "compatible", "gpio-leds") ||
        !(eq(str(node, "linux,default-trigger"), "heartbeat") ||
          eq(str(node, "function"), "heartbeat"))) return;

    long n;
    bytes gpios = prop(node, "gpios", &n);
    if (!gpios || n != 12 || !be32(gpios) || be32(gpios + 4) >= JH7110_AON_NGPIO ||
        be32(gpios + 8) > 1) return;    /* push-pull, active high or low */
    struct walk controller;
    walk_start(&controller);
    while (walk_next(&controller) > 0) {
        bytes pinctrl = controller.node[controller.depth - 1];
        if (phandle(pinctrl) != (long)be32(gpios)) continue;
        if (enabled(pinctrl) && has(pinctrl, "compatible", "starfive,jh7110-aon-pinctrl") &&
            number(pinctrl, "#gpio-cells", 0) == 2 && prop(pinctrl, "gpio-controller", &n)) {
            rv_hw.heartbeat_gpio = device_reg(&controller, 0, JH7110_AON_GPIO_SPAN);
            rv_hw.heartbeat_pin = (int)be32(gpios + 4);
            rv_hw.heartbeat_active_low = (int)be32(gpios + 8);
        }
        return;
    }
}

/* Linux describes STG clock/reset IDs locally, older StarFive U-Boot
 * numbers them across all banks. Both describe the same STG registers. */
static long phandle_reg(long id, int index);

/* the STG clock and reset block of the security parts (the TRNG, the
 * crypto engine and its PL080): their two clocks are STG 15 and 16 and
 * their reset STG 3 (or the legacy tree's 205, 206 and 131); 0 when node
 * names other ones */
static long sec_crg(bytes node)
{
    long nc, nr;
    bytes c = prop(node, "clocks", &nc), r = prop(node, "resets", &nr);
    if (!c || nc != 16 || !r || nr != 8 || be32(c) != be32(c + 8)) return 0;
    long clock = 0, reset = 0;
    if (!be32(c) || !be32(r)) return 0;
    struct walk provider;
    walk_start(&provider);
    while (walk_next(&provider) > 0) {
        bytes p = provider.node[provider.depth - 1];
        if (!enabled(p)) continue;
        long id = phandle(p);
        if (has(p, "compatible", "starfive,jh7110-stgcrg")) {
            if (id == (long)be32(c) && be32(c + 4) == 15 && be32(c + 12) == 16)
                clock = device_reg(&provider, 0, 0x7c);
            if (id == (long)be32(r) && be32(r + 4) == 3)
                reset = device_reg(&provider, 0, 0x7c);
        }
        if (id == (long)be32(c) && has(p, "compatible", "starfive,jh7110-clkgen") &&
            be32(c + 4) == 205 && be32(c + 12) == 206)
            clock = device_reg(&provider, 1, 0x7c);
        if (id == (long)be32(r) && has(p, "compatible", "starfive,jh7110-reset") &&
            be32(r + 4) == 131)
            reset = device_reg(&provider, 1, 0x7c);
    }
    return clock && clock == reset ? clock : 0;
}

static void read_trng(struct walk *w, bytes node)
{
    long base = device_reg(w, 0, 0x68), crg = sec_crg(node);
    if (base && crg) {
        rv_hw.trng = base;
        rv_hw.trng_crg = crg;
    }
}

/* the crypto engine (crypto(4)) and the PL080 its "dmas" name: the
 * request lines of "tx" (memory to the engine) and "rx", each on the
 * PL080's AHB2 port (the cells' second number, 2) */
static void read_crypto(struct walk *w, bytes node)
{
    long nd, nn;
    bytes d = prop(node, "dmas", &nd), names = prop(node, "dma-names", &nn);
    long base = device_reg(w, 0, 0x200), crg = sec_crg(node);
    if (!base || !crg || !d || nd != 24 || !names || be32(d) != be32(d + 12) ||
        be32(d + 8) != 2 || be32(d + 20) != 2) return;
    int tx_first = nn >= 3 && names[0] == 't' && names[1] == 'x' && !names[2];
    long sdma = phandle_reg(be32(d), 0);
    if (!sdma) return;
    rv_hw.crypto = base;
    rv_hw.crypto_crg = crg;
    rv_hw.sdma = sdma;
    rv_hw.sdma_tx = (int)be32(tx_first ? d + 4 : d + 16);
    rv_hw.sdma_rx = (int)be32(tx_first ? d + 16 : d + 4);
}

static void read_mmc(struct walk *w, bytes node, bytes alias)
{
    long addr = device_reg(w, 0, 0x204);
    /* The VisionFive 2 wires SDIO1 to the removable SD socket. Older
     * control trees leave out mmc1 from /aliases. */
    if (!addr || (alias ? node != alias : addr != 0x16020000L)) return;
    long fifo = number(node, "fifo-depth", 32);
    if (fifo < 2 || fifo > 4096) return;
    rv_hw.mmc = addr;
    rv_hw.mmc_fifo = (int)fifo;
    rv_hw.mmc_wide = number(node, "bus-width", 1) == 4;
    long n;
    rv_hw.mmc_hs = prop(node, "cap-sd-highspeed", &n) != 0;
    bytes irq = prop(node, "interrupts-extended", &n);
    rv_hw.mmc_irq_parent = 0;
    if (irq && n == 8) {
        rv_hw.mmc_irq_parent = be32(irq);
        rv_hw.mmc_irq = (int)be32(irq + 4);
    } else {
        rv_hw.mmc_irq = (int)number(node, "interrupts", 0);
        for (int i = w->depth - 1; i >= 0 && !rv_hw.mmc_irq_parent; i--)
            rv_hw.mmc_irq_parent = number(w->node[i], "interrupt-parent", 0);
    }
    /* The CIU clock's rate: clock-frequency, else the rate the tree
     * assigns it (the VisionFive 2's: assigned-clock-rates = 50 MHz for
     * the ciu clock, which U-Boot and Linux set). Without either, the
     * JH7110 CIU's 200 MHz upper bound keeps the card within its limits
     * at any lower rate; taking it for the 50 MHz the board runs made the
     * divider four times too big (6.25 MHz, 2-3 MB/s). */
    long assigned_n;
    bytes assigned = prop(node, "assigned-clock-rates", &assigned_n);
    long rate = assigned && assigned_n >= 4 ? (long)be32(assigned) : 0;
    rv_hw.mmc_clock = number(node, "clock-frequency", rate >= 1000000 && rate <= 204000000 ? rate : 200000000);
}

/* Device-tree helpers for the two rather different JH7110 PCIe
 * bindings: Linux's stgcrg/syscrg-local clock and reset numbers and
 * the older StarFive clkgen/reset numbers across all banks. */
static int string_index(bytes p, long n, const char *s)
{
    int index = 0;
    bytes end = p + n;
    while (p && p < end) {
        bytes nul = string_end(p, end);
        if (!nul) return -1;
        if (eq(p, s)) return index;
        index++;
        p = nul + 1;
    }
    return -1;
}

static bytes find_phandle(long id)
{
    struct walk w;
    walk_start(&w);
    while (walk_next(&w) > 0)
        if (phandle(w.node[w.depth - 1]) == id) return w.node[w.depth - 1];
    return 0;
}

static long phandle_reg(long id, int index)
{
    struct walk w;
    walk_start(&w);
    while (walk_next(&w) > 0) {
        if (phandle(w.node[w.depth - 1]) != id) continue;
        return device_reg(&w, index, 0);
    }
    return 0;
}

/* the pinmux cells under pinctrl group ph (its children's "pinmux"),
 * each with its child's pad settings: bias-disable, bias-pull-up/-down,
 * input-enable/-disable, input-schmitt-enable/-disable, drive-strength
 * (2, 4, 8, 12 mA) - the pad's bits 0 IE, 3 PU, 4 PD, 6 SMT, 2-1 DS */
static void read_pinmux(long ph, struct rv_pinned *b)
{
    struct walk w;
    walk_start(&w);
    while (walk_next(&w) > 0) {
        if (phandle(w.node[w.depth - 1]) != ph) continue;
        int d = w.depth;
        while (walk_next(&w) > 0 && w.depth > d) {
            bytes n = w.node[w.depth - 1];
            long len, x;
            bytes pm = prop(n, "pinmux", &len);
            if (!pm) continue;
            unsigned int set = 0, clear = 0;
            if (prop(n, "bias-disable", &x)) clear |= 8U | 16U;
            if (prop(n, "bias-pull-up", &x)) { set |= 8U; clear |= 16U; }
            if (prop(n, "bias-pull-down", &x)) { set |= 16U; clear |= 8U; }
            if (prop(n, "input-enable", &x)) set |= 1U;
            if (prop(n, "input-disable", &x)) clear |= 1U;
            if (prop(n, "input-schmitt-enable", &x)) set |= 64U;
            if (prop(n, "input-schmitt-disable", &x)) clear |= 64U;
            long ma = number(n, "drive-strength", 0);
            if (ma) { set |= (unsigned int)(ma >= 12 ? 3 : ma >= 8 ? 2 : ma >= 4 ? 1 : 0) << 1; clear |= 6U; }
            for (long i = 0; i + 4 <= len && b->npins < 8; i += 4) {
                b->pins[b->npins] = (unsigned int)be32(pm + i);
                b->pad_set[b->npins] = set;
                b->pad_clear[b->npins] = clear & ~set;
                b->npins++;
            }
        }
        return;
    }
}

/* a pinned SYSCRG device's clock, reset and pins (0 base: not usable) */
static void read_pinned(bytes node, struct rv_pinned *b, long syscrg_ph, long reset_ph)
{
    long nc, nr, np;
    bytes c = prop(node, "clocks", &nc), r = prop(node, "resets", &nr), pc = prop(node, "pinctrl-0", &np);
    if (!b->base || !c || nc < 8 || !r || nr < 8 || be32(c) != (unsigned long)syscrg_ph ||
        (be32(r) != (unsigned long)syscrg_ph && be32(r) != (unsigned long)reset_ph)) {
        b->base = 0;
        return;
    }
    b->clk = (int)be32(c + 4);
    b->rst = (int)be32(r + 4);
    if (pc && np >= 4) read_pinmux((long)be32(pc), b);
}

static int phandle_is(long id, const char *compatible)
{
    bytes node = find_phandle(id);
    return node && has(node, "compatible", compatible);
}

static long compatible_reg(const char *compatible, int index)
{
    struct walk w;
    walk_start(&w);
    while (walk_next(&w) > 0)
        if (has(w.node[w.depth - 1], "compatible", compatible))
            return device_reg(&w, index, 0);
    return 0;
}

/* A named register tuple. The PCIe node's reg-names order changed
 * between the bindings, and the address layout is the reliable fallback. */
static long pcie_named_reg(struct walk *w, bytes node, const char *name, long *size)
{
    long rn, nn = 0;
    int pac, psc;
    bytes rp = reg(w, &rn, &pac, &psc);
    if (!rp || !psc) return 0;
    bytes names = prop(node, "reg-names", &nn);
    int want = string_index(names, nn, name);
    int width = 4 * (pac + psc);
    long fallback = 0, fallback_size = 0;
    for (int i = 0; i * width + width <= rn; i++) {
        bytes q = rp + i * width;
        long addr = (long)cells(q, pac), len = (long)cells(q + 4 * pac, psc);
        int low = addr < 0x100000000L;
        if ((name[0] == 'a' && low) || (name[0] != 'a' && !low)) {
            fallback = addr;
            fallback_size = len;
        }
        if (i == want) {
            *size = len;
            return addr;
        }
    }
    *size = fallback_size;
    return fallback;
}

static void pcie_clock_reset(bytes node)
{
    long nc, nr;
    bytes c = prop(node, "clocks", &nc), r = prop(node, "resets", &nr);
    rv_hw.pc.pcie_noc_clock = 0;
    rv_hw.pc.pcie_stgclks = 0;
    rv_hw.pc.pcie_stgresets = 0;
    if (c)
        for (long i = 0; i + 8 <= nc; i += 8) {
            long ph = (long)be32(c + i), id = (long)be32(c + i + 4);
            if (id == 96) rv_hw.pc.pcie_noc_clock = 1;   /* SYSCRG NOC_BUS_STG_AXI */
            int stg = phandle_is(ph, "starfive,jh7110-stgcrg") ? (int)id :
                      phandle_is(ph, "starfive,jh7110-clkgen") && id >= 190 && id < 219 ?
                      (int)id - 190 : -1;
            if (stg >= 8 && stg <= 13) {
                rv_hw.pc.pcie_stgclks |= 1U << stg;
                if (!rv_hw.pc.pcie_stgcrg)
                    rv_hw.pc.pcie_stgcrg = phandle_reg(ph, stg == (int)id ? 0 : 1);
            }
        }
    if (r)
        for (long i = 0; i + 8 <= nr; i += 8) {
            long ph = (long)be32(r + i), id = (long)be32(r + i + 4);
            int local = phandle_is(ph, "starfive,jh7110-stgcrg") ? (int)id :
                        phandle_is(ph, "starfive,jh7110-reset") && id >= 128 && id < 160 ?
                        (int)id - 128 : -1;
            if (local >= 11 && local <= 22) {
                rv_hw.pc.pcie_stgresets |= 1U << local;
                if (!rv_hw.pc.pcie_stgcrg)
                    rv_hw.pc.pcie_stgcrg = phandle_reg(ph, local == (int)id ? 0 : 1);
            }
        }
}

static void pcie_gpio_prop(bytes node, const char *name, int *pin, int *active_low)
{
    long n;
    bytes g = prop(node, name, &n);
    if (!g || n != 12) return;
    long base = phandle_reg((long)be32(g), 0);
    if (!base || be32(g + 4) >= 64) return;
    rv_hw.pc.pcie_gpio = base;
    *pin = (int)be32(g + 4);
    *active_low = (int)(be32(g + 8) & 1);
}

static void pcie_phy(bytes node)
{
    rv_hw.pc.pcie_phy_mode = rv_hw.pc.pcie_phy_usb = rv_hw.pc.pcie_phy_connect = -1;
    long n;
    bytes ph = prop(node, "phys", &n);
    if (!ph || n < 4) return;
    long id = (long)be32(ph);
    bytes phy = find_phandle(id);
    if (!phy || !has(phy, "compatible", "starfive,jh7110-pcie-phy")) return;
    rv_hw.pc.pcie_phy = phandle_reg(id, 0);
    bytes x = prop(phy, "starfive,stg-syscon", &n);
    if (x && n == 12) {
        rv_hw.pc.pcie_phy_mode = (int)be32(x + 4);
        rv_hw.pc.pcie_phy_usb = (int)be32(x + 8);
    }
    x = prop(phy, "starfive,sys-syscon", &n);
    if (x && n == 8) rv_hw.pc.pcie_phy_connect = (int)be32(x + 4);
    if (!rv_hw.pc.pcie_syscon) {
        x = prop(phy, "starfive,sys-syscon", &n);
        if (x && n >= 4) rv_hw.pc.pcie_syscon = phandle_reg((long)be32(x), 0);
    }
}

/* A PCIe host: the generic ECAM one, or the JH7110 PLDA host. For both,
 * ranges supplies the CPU and PCI addresses of the memory windows. */
static int pci_want;                   /* the JH7110 domain read_pci_one fills rv_hw.pc with */

static void read_pci_one(struct walk *w, bytes node)
{
    int generic = has(node, "compatible", "pci-host-ecam-generic");
    int jh = rv_hw.jh7110 && has(node, "compatible", "starfive,jh7110-pcie");
    if (!enabled(node) || (!generic && !jh) || (!jh && pci_want)) return;
    long rn;
    int pac, psc;
    bytes rp = reg(w, &rn, &pac, &psc);
    if (!rp || !psc || rn < 4 * (pac + psc)) return;

    if (jh) {
        long cfg_size = 0, apb_size = 0;
        long cfg = pcie_named_reg(w, node, "cfg", &cfg_size);
        if (!cfg) cfg = pcie_named_reg(w, node, "config", &cfg_size);
        long apb = pcie_named_reg(w, node, "apb", &apb_size);
        if (!apb) apb = pcie_named_reg(w, node, "reg", &apb_size);
        if (!cfg || !apb || cfg_size <= 0) return;
        int domain = (int)number(node, "linux,pci-domain", apb == 0x2b000000L ? 0 : 1);
        if (domain != pci_want) return;
        rv_hw.pc.pcie_cfg = cfg;
        rv_hw.pc.pcie_cfg_size = cfg_size;
        rv_hw.pc.pcie_apb = apb;
        rv_hw.pc.pcie_domain = domain;
        rv_hw.pc.pcie_syscrg = rv_hw.syscrg;
        rv_hw.pc.pcie_perst = rv_hw.pc.pcie_power = -1;
        pcie_clock_reset(node);
        long n;
        bytes x = prop(node, "starfive,stg-syscon", &n);
        if (x && n >= 4) rv_hw.pc.pcie_stgcon = phandle_reg((long)be32(x), 0);
        if (x && n == 20) {
            rv_hw.pc.pcie_ar = (int)be32(x + 4);
            rv_hw.pc.pcie_aw = (int)be32(x + 8);
            rv_hw.pc.pcie_rp_nep = (int)be32(x + 12);
            rv_hw.pc.pcie_lnksta = (int)be32(x + 16);
        } else {
            long base = domain == 0 ? 0x48 : 0x1f8;
            rv_hw.pc.pcie_ar = (int)(base + 0x78);
            rv_hw.pc.pcie_aw = (int)(base + 0x7c);
            rv_hw.pc.pcie_rp_nep = (int)(base + 0xe8);
            rv_hw.pc.pcie_lnksta = (int)(base + 0x170);
        }
        pcie_gpio_prop(node, "perst-gpios", &rv_hw.pc.pcie_perst, &rv_hw.pc.pcie_perst_low);
        if (rv_hw.pc.pcie_perst < 0)
            pcie_gpio_prop(node, "reset-gpios", &rv_hw.pc.pcie_perst, &rv_hw.pc.pcie_perst_low);
        pcie_gpio_prop(node, "enable-gpios", &rv_hw.pc.pcie_power, &rv_hw.pc.pcie_power_low);
        if (rv_hw.pc.pcie_perst < 0) {
            /* StarFive's U-Boot control tree drives PERST through pinctrl
             * groups instead of a GPIO reference. Its board wiring is fixed. */
            if (!rv_hw.pc.pcie_gpio)
                rv_hw.pc.pcie_gpio = compatible_reg("starfive,jh7110-sys-pinctrl", 0);
            if (rv_hw.pc.pcie_gpio) {
                rv_hw.pc.pcie_perst = rv_hw.pc.pcie_domain == 0 ? 26 : 28;
                rv_hw.pc.pcie_perst_low = 1;
            }
        }
        pcie_phy(node);
    } else {
        long base = (long)cells(rp, pac), size = (long)cells(rp + 4 * pac, psc);
        if (base <= 0 || size <= 0) return;
        rv_hw.pc.pci_ecam = base;
        rv_hw.pc.pci_ecam_size = size;
    }

    rv_hw.pc.pci_mem32 = rv_hw.pc.pci_mem32_size = 0;
    rv_hw.pc.pci_mem64 = rv_hw.pc.pci_mem64_size = 0;
    rv_hw.pc.pci_mem32_pci = rv_hw.pc.pci_mem64_pci = 0;
    long n = 0, width = (3 + pac + (int)number(node, "#size-cells", 2)) * 4;
    bytes p = prop(node, "ranges", &n);
    for (long i = 0; p && i + width <= n; i += width) {
        unsigned long space = be32(p + i) & 0x03000000UL;
        long pciaddr = (long)cells(p + i + 4, 2);
        long parent = (long)cells(p + i + 12, pac);
        long len = (long)cells(p + i + 12 + 4 * pac, (int)number(node, "#size-cells", 2));
        if (len <= 0) continue;
        if (space == 0x02000000UL && !rv_hw.pc.pci_mem32) {
            rv_hw.pc.pci_mem32 = parent;
            rv_hw.pc.pci_mem32_size = len;
            rv_hw.pc.pci_mem32_pci = pciaddr;
        } else if (space == 0x03000000UL && !rv_hw.pc.pci_mem64) {
            rv_hw.pc.pci_mem64 = parent;
            rv_hw.pc.pci_mem64_size = len;
            rv_hw.pc.pci_mem64_pci = pciaddr;
        }
    }
    if (jh) {
        rv_hw.pc.pci_ecam = rv_hw.pc.pcie_cfg;
        rv_hw.pc.pci_ecam_size = rv_hw.pc.pcie_cfg_size;
    }
    /* INTx: an ECAM host's interrupt-map (child address, pin -> PLIC
     * interrupt), or the PLDA host's own interrupt that carries INTx */
    rv_hw.pc.pci_irq = -1;
    rv_hw.pc.pci_intmap = 0;
    long nm = 0;
    bytes map = prop(node, "interrupt-map", &n), mask = prop(node, "interrupt-map-mask", &nm);
    if (map && mask && nm == 16) {
        rv_hw.pc.pci_intmap = map;
        rv_hw.pc.pci_intmap_len = n;
        for (int i = 0; i < 4; i++) rv_hw.pc.pci_intmap_mask[i] = (unsigned int)be32(mask + 4 * i);
    }
    if (jh) rv_hw.pc.pci_irq = (int)number(node, "interrupts", -1);
}

/* pcie0 (or an ECAM host) into rv_hw.pc; on the JH7110 pcie1 (the
 * VisionFive 2's M.2 slot) into rv_hw.pc1, read by the same code */
static void read_pci(struct walk *w, bytes node)
{
    pci_want = 0;
    read_pci_one(w, node);
    if (!rv_hw.jh7110) return;
    struct rv_pcie_hw keep = rv_hw.pc;
    rv_hw.pc = rv_hw.pc1;
    pci_want = 1;
    read_pci_one(w, node);
    rv_hw.pc1 = rv_hw.pc;
    rv_hw.pc = keep;
    pci_want = 0;
}

static void read_uart(struct walk *w, bytes node)
{
    if (!enabled(node) ||
        !(has(node, "compatible", "ns16550a") || has(node, "compatible", "ns16550") ||
          has(node, "compatible", "snps,dw-apb-uart"))) return;
    rv_hw.uart = device_addr(w);
    rv_hw.uart_clock = number(node, "clock-frequency", 0);
    rv_hw.uart_shift = (int)number(node, "reg-shift", 0);
    rv_hw.uart_width = (int)number(node, "reg-io-width", 1);
}

static long uart_clock(bytes uart)
{
    long n;
    bytes clocks = prop(uart, "clocks", &n);
    if (!clocks || n < 4) return 0;
    long id = (long)be32(clocks);
    struct walk w;
    walk_start(&w);
    while (walk_next(&w) > 0) {
        bytes node = w.node[w.depth - 1];
        if (phandle(node) == id && has(node, "compatible", "fixed-clock"))
            return number(node, "clock-frequency", 0);
    }
    return 0;
}

static void read_memory(struct walk *w, long image)
{
    long n;
    int a, s;
    bytes p = reg(w, &n, &a, &s);
    if (!p || !s) return;
    for (long i = 0; i + 4 * (a + s) <= n; i += 4 * (a + s)) {
        long base = (long)cells(p + i, a), size = (long)cells(p + i + 4 * a, s);
        if (base >= RV_GIGAPAGE && base % RV_GIGAPAGE == 0 && base < RV_IO_VA &&
            size > 0 && size <= RV_IO_VA - base && image == base + RV_MEGAPAGE) {
            rv_hw.ram = base;
            rv_hw.memsz = size;
            return;
        }
    }
}

static int fdt_open(const void *dtb)
{
    if (!dtb) return -1;
    blob = dtb;
    if (be32(blob) != 0xd00dfeedUL) return -1;
    blob_size = be32(blob + 4);
    if (blob_size < 40 || blob_size > 16 * 1024 * 1024 || be32(blob + 20) < 17 ||
        be32(blob + 24) > 17) return -1;
    long so = be32(blob + 8), ss = be32(blob + 36);
    long no = be32(blob + 12), ns = be32(blob + 32), ro = be32(blob + 16);
    if (so < 40 || so % 4 || so > blob_size || ss > blob_size - so ||
        no < 40 || no > blob_size || ns > blob_size - no ||
        ro < 40 || ro % 8 || ro > so - 16) return -1;
    structure = blob + so;
    struct_end = structure + ss;
    strings = blob + no;
    strings_end = strings + ns;
    reservations = blob + ro;
    return 0;
}

int rv_fdt_read(const void *dtb, long hart, long image)
{
    if (fdt_open(dtb) < 0) return -1;
    bytes chosen = at_path((bytes)"/chosen"), cpus = at_path((bytes)"/cpus");
    if (!chosen || !cpus) return -1;
    bytes uart = at_path(console_path(chosen)), plic = 0;
    long uart_parent = 0, boot_intc = 0, hart_intc[NCPU] = { 0 };
    bytes i2c5 = 0;
    long syscrg_ph = 0, reset_ph = 0, reset_base = 0;
    bytes i2c_node[2] = { 0, 0 }, pwm_node = 0, spi0_node = 0;
    bytes mmc1 = at_path(str(at_path((bytes)"/aliases"), "mmc1"));
    rv_hw.hart[0] = hart;             /* kernel CPU 0 is the firmware's boot hart */
    rv_hw.nharts = 1;
    rv_hw.plic_context = -1;
    for (int l = 0; l < NCPU; l++) rv_hw.plic_ctx[l] = -1;
    rv_hw.timebase = number(cpus, "timebase-frequency", 0);
    rv_hw.initrd = number(chosen, "linux,initrd-start", 0);
    rv_hw.initrd_end = number(chosen, "linux,initrd-end", 0);
    rv_hw.args = (const char *)str(chosen, "bootargs");
    int gmac_port = gmac_option(rv_hw.args);
    rv_hw.rng_seed = (unsigned char *)prop(chosen, "rng-seed", &rv_hw.rng_len);
    rv_hw.kaslr_seed = (unsigned char *)prop(chosen, "kaslr-seed", &rv_hw.kaslr_len);

    struct walk w;
    int rc, found_boot = 0;
    long property_len;
    walk_start(&w);
    while ((rc = walk_next(&w)) > 0) {
        bytes node = w.node[w.depth - 1];
        if (w.depth == 1) rv_hw.jh7110 = has(node, "compatible", "starfive,jh7110");
        if (rv_hw.jh7110 && enabled(node)) {
            if (has(node, "compatible", "starfive,jh7110-wdt") ||
                has(node, "compatible", "starfive,dskit-wdt"))
                rv_hw.wdt = device_reg(&w, 0, JH7110_WDT_SPAN);
            if (has(node, "compatible", "starfive,jh7110-syscrg") ||
                has(node, "compatible", "starfive,jh7110-clkgen")) {
                rv_hw.syscrg = device_reg(&w, 0, JH7110_SYSCRG_SPAN);
                syscrg_ph = phandle(node);
            }
            if (has(node, "compatible", "starfive,jh7110-reset")) {
                reset_base = device_reg(&w, 0, JH7110_SYSCRG_SPAN);
                reset_ph = phandle(node);
            }
            if (has(node, "compatible", "snps,designware-i2c") &&
                device_addr(&w) == JH7110_I2C5_BASE) i2c5 = node;
            if (has(node, "compatible", "snps,designware-i2c") && enabled(node) &&
                (device_addr(&w) == JH7110_I2C0_BASE || device_addr(&w) == JH7110_I2C5_BASE)) {
                struct rv_pinned *b = &rv_hw.i2c[device_addr(&w) == JH7110_I2C0_BASE ? 0 : 1];
                b->base = device_reg(&w, 0, 0x100);
                i2c_node[b - rv_hw.i2c] = node;
            }
            if (has(node, "compatible", "opencores,pwm-v1") && enabled(node)) {
                rv_hw.pwm.base = device_reg(&w, 0, 0x40);
                pwm_node = node;
            }
            if (has(node, "compatible", "arm,pl022") && enabled(node) && device_addr(&w) == JH7110_SPI0_BASE) {
                rv_hw.spi0.base = device_reg(&w, 0, 0x30);
                spi0_node = node;
            }
            if (has(node, "compatible", "starfive,jh7110-clkgen"))
                rv_hw.aoncrg = device_reg(&w, 2, 0x40);
            if (has(node, "compatible", "starfive,jh7110-aoncrg"))
                rv_hw.aoncrg = device_reg(&w, 0, 0x40);
            if (has(node, "compatible", "starfive,jh7110-sys-pinctrl"))
                rv_hw.sysgpio = device_reg(&w, 0, 0x300);
            if (number(node, "cache-block-size", 0) == 64 &&
                (has(node, "compatible", "sifive,ccache0") ||
                 has(node, "compatible", "sifive,fu740-c000-ccache")))
                rv_hw.ccache = device_reg(&w, 0, 0x208);
            read_gmac(&w, node, gmac_port);
            if (!rv_hw.heartbeat_gpio) read_heartbeat(&w, node);
        }
        if (w.depth == 2 && enabled(node) && eq(str(node, "device_type"), "memory"))
            read_memory(&w, image);
        if (w.depth == 3 && w.node[1] == cpus) {
            long id = cpu_id(node);
            if (id < 0) continue;
            if (id == hart) {
                found_boot = 1;
                read_cpu(node, 0);
            } else if (rv_hw.nharts < NCPU) {
                int logical = rv_hw.nharts++;
                rv_hw.hart[logical] = id;
                read_cpu(node, logical);
            }
        }
        if (w.depth == 4 && w.node[1] == cpus && has(node, "compatible", "riscv,cpu-intc")) {
            long id = cpu_id(w.node[2]);
            if (id == hart) boot_intc = hart_intc[0] = phandle(node);
            else for (int l = 1; l < rv_hw.nharts && l < NCPU; l++)
                if (rv_hw.hart[l] == id) hart_intc[l] = phandle(node);
        }
        if ((enabled(node) && has(node, "compatible", "starfive,jh7110-trng")) ||
            (rv_hw.jh7110 && has(node, "compatible", "starfive,trng")))
            read_trng(&w, node);
        if (rv_hw.jh7110 && enabled(node) && has(node, "compatible", "starfive,jh7110-crypto"))
            read_crypto(&w, node);
        read_pci(&w, node);
        if (rv_hw.jh7110 && enabled(node) && !prop(node, "non-removable", &property_len) &&
            (has(node, "compatible", "starfive,jh7110-mmc") ||
             has(node, "compatible", "snps,dw-mshc")))
            read_mmc(&w, node, mmc1);
        if (node == uart) {
            read_uart(&w, node);
            for (int i = w.depth - 1; i >= 0 && !uart_parent; i--)
                uart_parent = number(w.node[i], "interrupt-parent", 0);
        }
    }
    if (rc < 0 || !found_boot || !rv_hw.ram || rv_hw.timebase < 1000 ||
        !rv_hw.uart || rv_hw.uart_shift < 0 || rv_hw.uart_shift > 2 ||
        (rv_hw.uart_width != 1 && rv_hw.uart_width != 4) ||
        (rv_hw.uart_width == 4 && (rv_hw.uart_shift != 2 || rv_hw.uart % 4)) ||
        rv_hw.uart < 0 || rv_hw.uart >= RV_IO_VA ||
        rv_hw.uart % RV_MEGAPAGE > RV_MEGAPAGE - 32) return -1;
    if ((long)blob < rv_hw.ram || (long)blob - rv_hw.ram > rv_hw.memsz ||
        blob_size > rv_hw.memsz - ((long)blob - rv_hw.ram)) return -1;
    if (!rv_hw.uart_clock) rv_hw.uart_clock = uart_clock(uart);

    walk_start(&w);
    while (uart_parent && walk_next(&w) > 0) {
        bytes node = w.node[w.depth - 1];
        if (phandle(node) == uart_parent && enabled(node) &&
            (has(node, "compatible", "sifive,plic-1.0.0") || has(node, "compatible", "riscv,plic0"))) {
            plic = node;
            rv_hw.plic = device_addr(&w);
            break;
        }
    }
    if (plic && boot_intc && rv_hw.plic > 0 && rv_hw.plic < RV_IO_VA &&
        rv_hw.plic % RV_MEGAPAGE == 0) {
        long n;
        bytes p = prop(plic, "interrupts-extended", &n);
        rv_hw.plic_sources = (int)number(plic, "riscv,ndev", 0);
        rv_hw.uart_irq = (int)number(uart, "interrupts", 0);
        /* the S-mode external interrupt (9) of each hart's own controller */
        for (long i = 0; p && i + 8 <= n && i / 8 < 512; i += 8)
            for (int l = 0; l < NCPU; l++)
                if (hart_intc[l] && be32(p + i) == (unsigned long)hart_intc[l] && be32(p + i + 4) == 9)
                    rv_hw.plic_ctx[l] = (int)(i / 8);
        rv_hw.plic_context = rv_hw.plic_ctx[0];
    }
    if (i2c5 && rv_hw.syscrg && syscrg_ph) {
        long nc, nr;
        bytes c = prop(i2c5, "clocks", &nc), r = prop(i2c5, "resets", &nr);
        rv_hw.pmic_i2c = c && nc == 8 && r && nr == 8 &&
            be32(c) == (unsigned long)syscrg_ph && be32(c + 4) == JH7110_I2C5_CLK &&
            be32(r + 4) == JH7110_I2C5_RST &&
            (be32(r) == (unsigned long)syscrg_ph ||
             (reset_ph && be32(r) == (unsigned long)reset_ph && reset_base == rv_hw.syscrg));
    }
    for (int k = 0; k < 2; k++) read_pinned(i2c_node[k], &rv_hw.i2c[k], syscrg_ph, reset_ph);
    read_pinned(pwm_node, &rv_hw.pwm, syscrg_ph, reset_ph);
    read_pinned(spi0_node, &rv_hw.spi0, syscrg_ph, reset_ph);
    for (int p = 0; p < 2; p++)
        if (rv_hw.gmac[p].irq && (!plic || rv_hw.gmac[p].irq_parent != uart_parent))
            rv_hw.gmac[p].irq = -1;
    if (!plic || rv_hw.mmc_irq_parent != uart_parent) rv_hw.mmc_irq = -1;
    return 0;
}

/* Reserve everything the loader put in RAM before frames are handed out. */
void rv_fdt_reserve(void)
{
    mem_reserve((long)blob, blob_size);
    mem_reserve(rv_hw.initrd, rv_hw.initrd_end - rv_hw.initrd);
    for (bytes p = reservations; p + 16 <= structure; p += 16) {
        long base = (long)cells(p, 2), size = (long)cells(p + 8, 2);
        if (!base && !size) break;
        mem_reserve(base, size);
    }
    bytes reserved = at_path((bytes)"/reserved-memory");
    if (!reserved) return;
    struct walk w;
    walk_start(&w);
    while (walk_next(&w) > 0) {
        if (w.depth != 3 || w.node[1] != reserved || !enabled(w.node[2])) continue;
        long n;
        int a, s;
        bytes p = reg(&w, &n, &a, &s);
        if (!p || !s) continue;
        for (long i = 0; i + 4 * (a + s) <= n; i += 4 * (a + s))
            mem_reserve((long)cells(p + i, a), (long)cells(p + i + 4 * a, s));
    }
}


/* Drivers that start late (the display) ask the device tree at run
 * time: the blob stays reserved (rv_fdt_reserve). */
static int find_compatible(const char *compatible, struct walk *w)
{
    walk_start(w);
    while (walk_next(w) > 0) {
        bytes node = w->node[w->depth - 1];
        if (enabled(node) && has(node, "compatible", compatible)) return 1;
    }
    return 0;
}

long rv_fdt_reg(const char *compatible, int index, long *size)
{
    struct walk w;
    if (!blob || !find_compatible(compatible, &w)) return 0;
    long n;
    int a, s;
    bytes p = reg(&w, &n, &a, &s);
    if (!p || n < (index + 1) * 4 * (a + s)) return 0;
    p += index * 4 * (a + s);
    if (size) *size = s ? (long)cells(p + 4 * a, s) : 0;
    return device_reg(&w, index, 0);
}

static const struct { const char *compatible; char kind; } ref_kinds[] = {
    { "starfive,jh7110-syscrg", RV_REF_SYSCRG },
    { "starfive,jh7110-aoncrg", RV_REF_AONCRG },
    { "starfive,jh7110-stgcrg", RV_REF_STGCRG },
    { "starfive,jh7110-voutcrg", RV_REF_VOUTCRG },
    { "starfive,jh7110-pmu", RV_REF_PMU },
    { "fixed-clock", RV_REF_FIXED },
};

/* the enabled node whose first register block starts at reg */
static int find_reg(long reg, struct walk *w)
{
    walk_start(w);
    while (walk_next(w) > 0) {
        bytes node = w->node[w->depth - 1];
        long n;
        if (enabled(node) && prop(node, "reg", &n) && device_reg(w, 0, 0) == reg) return 1;
    }
    return 0;
}

static int ref_of(bytes node, const char *list, const char *name, struct rv_ref *ref);

/* rv_fdt_ref for the node at reg, where several share a compatible
 * (the two Ethernet ports) */
int rv_fdt_ref_at(long reg, const char *list, const char *name, struct rv_ref *ref)
{
    struct walk w;
    if (!blob || !find_reg(reg, &w)) return -1;
    return ref_of(w.node[w.depth - 1], list, name, ref);
}

/* a "<&syscon offset shift>" property of the node at reg (the JH7110's
 * starfive,syscon): the syscon's registers, the offset and the shift */
int rv_fdt_syscon_at(long reg, const char *name, long *base, long *offset, long *shift)
{
    struct walk w;
    long n;
    if (!blob || !find_reg(reg, &w)) return -1;
    bytes p = prop(w.node[w.depth - 1], name, &n);
    if (!p || n < 12) return -1;
    *base = phandle_reg((long)be32(p), 0);
    *offset = (long)be32(p + 4);
    *shift = (long)be32(p + 8);
    return *base ? 0 : -1;
}

/* Entry NAME (or entry 0 for a null NAME) of a phandle list ("clocks",
 * "resets", "power-domains") of the first enabled node with this
 * compatible: its provider's kind and registers and the specifier's
 * index, or a fixed clock's rate. 0 found, -1 not. */
int rv_fdt_ref(const char *compatible, const char *list, const char *name, struct rv_ref *ref)
{
    struct walk w;
    if (!blob || !find_compatible(compatible, &w)) return -1;
    return ref_of(w.node[w.depth - 1], list, name, ref);
}

static int ref_of(bytes node, const char *list, const char *name, struct rv_ref *ref)
{
    long n, nn = 0;
    bytes p = prop(node, list, &n);
    if (!p) return -1;
    const char *names = list[0] == 'c' ? "clock-names" : list[0] == 'r' ? "reset-names" : "power-domain-names";
    bytes np = name ? prop(node, names, &nn) : 0;
    int want = name ? string_index(np, nn, name) : 0;
    if (want < 0) return -1;
    const char *cells_key = list[0] == 'c' ? "#clock-cells" : list[0] == 'r' ? "#reset-cells" : "#power-domain-cells";
    for (int i = 0; n >= 4; i++) {
        bytes provider = find_phandle((long)be32(p));
        if (!provider) return -1;
        long c = number(provider, cells_key, 1);
        if (c < 0 || c > 2 || n < 4 + 4 * c) return -1;
        if (i == want) {
            ref->kind = 0;
            for (unsigned k = 0; k < sizeof ref_kinds / sizeof ref_kinds[0]; k++)
                if (has(provider, "compatible", ref_kinds[k].compatible)) ref->kind = ref_kinds[k].kind;
            ref->base = phandle_reg((long)be32(p), 0);
            ref->id = c ? (long)be32(p + 4) : number(provider, "clock-frequency", 0);
            return 0;
        }
        p += 4 + 4 * c;
        n -= 4 + 4 * c;
    }
    return -1;
}

#endif
