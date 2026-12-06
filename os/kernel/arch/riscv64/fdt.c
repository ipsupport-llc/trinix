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

static void read_gmac(struct walk *w, bytes node, int selected)
{
    if (selected == -2 || !(has(node, "compatible", "starfive,jh7110-dwmac") ||
        has(node, "compatible", "starfive,jh7110-eqos-5.20"))) return;
    long base = device_reg(w, 0, 0x1164);
    int port = base == 0x16030000L ? 0 : base == 0x16040000L ? 1 : -1;
    if (port < 0 || (selected >= 0 && port != selected) ||
        (rv_hw.gmac && rv_hw.gmac_port <= port)) return;
    bytes mode = str(node, "phy-mode");
    if (port == 1 ? !eq(mode, "rmii") :
        !(eq(mode, "rgmii-id") || eq(mode, "rgmii"))) return;

    long phy = number(node, "phy-handle", 0);
    int phy_addr = -1;              /* legacy control tree: find PHY on the wire */
    if (phy) {
        struct walk child = *w;
        while (walk_next(&child) > 0 && child.depth > w->depth &&
               child.node[w->depth - 1] == node) {
            bytes p = child.node[child.depth - 1];
            if (phandle(p) != phy || !enabled(p)) continue;
            long addr = number(p, "reg", -1);
            if (addr >= 0 && addr < 32) phy_addr = (int)addr;
            break;
        }
        if (phy_addr < 0) return;
    }

    long n = 0;
    bytes mac = prop(node, "local-mac-address", &n);
    if (n != 6 || !valid_mac(mac)) mac = prop(node, "mac-address", &n);
    int valid = n == 6 && valid_mac(mac);
    for (int i = 0; i < 6; i++) rv_hw.gmac_mac[i] = valid ? mac[i] : 0;
    rv_hw.gmac = base;
    rv_hw.gmac_port = port;
    rv_hw.gmac_phy = phy_addr;
    rv_hw.gmac_irq = 0;
    rv_hw.gmac_irq_parent = 0;
    bytes irq = prop(node, "interrupts-extended", &n);
    if (irq && n >= 8) {
        rv_hw.gmac_irq_parent = be32(irq);
        rv_hw.gmac_irq = (int)be32(irq + 4);
    } else {
        for (int i = w->depth - 1; i >= 0 && !rv_hw.gmac_irq_parent; i--)
            rv_hw.gmac_irq_parent = number(w->node[i], "interrupt-parent", 0);
        /* The first interrupt is macirq on the JH7110. */
        irq = prop(node, "interrupts", &n);
        if (irq && n >= 4) rv_hw.gmac_irq = (int)be32(irq);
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
static void read_trng(struct walk *w, bytes node)
{
    long nc, nr;
    bytes c = prop(node, "clocks", &nc), r = prop(node, "resets", &nr);
    if (!c || nc != 16 || !r || nr != 8 || be32(c) != be32(c + 8)) return;
    long base = device_reg(w, 0, 0x68), clock = 0, reset = 0;
    if (!base || !be32(c) || !be32(r)) return;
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
    if (clock && clock == reset) {
        rv_hw.trng = base;
        rv_hw.trng_crg = clock;
    }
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
    /* The JH7110 CIU is rated for at most 200 MHz. Using the upper
     * bound keeps the card within its clock limits at any lower rate. */
    rv_hw.mmc_clock = number(node, "clock-frequency", 200000000);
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
    long uart_parent = 0, boot_intc = 0;
    bytes i2c5 = 0;
    long syscrg_ph = 0, reset_ph = 0, reset_base = 0;
    bytes mmc1 = at_path(str(at_path((bytes)"/aliases"), "mmc1"));
    rv_hw.hart[0] = hart;             /* kernel CPU 0 is the firmware's boot hart */
    rv_hw.nharts = 1;
    rv_hw.plic_context = -1;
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
            if (has(node, "compatible", "starfive,jh7110-clkgen"))
                rv_hw.aoncrg = device_reg(&w, 2, 0x40);
            if (has(node, "compatible", "starfive,jh7110-aoncrg"))
                rv_hw.aoncrg = device_reg(&w, 0, 0x40);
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
        if (w.depth == 4 && w.node[1] == cpus && cpu_id(w.node[2]) == hart &&
            has(node, "compatible", "riscv,cpu-intc")) boot_intc = phandle(node);
        if ((enabled(node) && has(node, "compatible", "starfive,jh7110-trng")) ||
            (rv_hw.jh7110 && has(node, "compatible", "starfive,trng")))
            read_trng(&w, node);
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
        for (long i = 0; p && i + 8 <= n && i / 8 < 512; i += 8)
            if (be32(p + i) == (unsigned long)boot_intc && be32(p + i + 4) == 9)
                rv_hw.plic_context = (int)(i / 8);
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
    if (rv_hw.gmac_irq && (!plic || rv_hw.gmac_irq_parent != uart_parent))
        rv_hw.gmac_irq = -1;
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

#endif
