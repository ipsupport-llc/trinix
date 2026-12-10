/* gmacclk.c - the JH7110 Ethernet ports' clocks, resets and interface
 * mode, set up by the kernel, not left from the firmware.
 *
 * Linux's device tree names a port's clocks (stmmaceth, pclk, ptp_ref,
 * tx, gtx), its resets (stmmaceth, ahb) and its interface select
 * (starfive,syscon = <&syscon offset shift>, 3 bits: 1 RGMII, 4 RMII);
 * the indices below are the same. It does not say how the transmit clock
 * is made, which is the clock tree's (as Linux's clk-starfive-jh7110-{sys,aon}.c describe it): the
 * named "tx" is an inverter after a gated mux whose parents are the
 * RGMII transmit clock (gtxclk, a divider of PLL0 in the system CRG)
 * and the RMII clock (rmii_rtx, a divider of the board's 50 MHz RMII
 * reference); the receive clock is a mux of the same kind. For RGMII
 * the transmit clock follows the link: 125, 25 or 2.5 MHz; for RMII it
 * is 25 or 2.5 MHz. Port 0's clocks are in the always-on CRG, port 1's
 * in the system CRG; both gtxclk dividers are in the system CRG. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"

/* The clock tree's indices (the CRGs' own, which Linux's tree uses too),
 * the resets and the interface select: Linux's tree says the same for
 * the named clocks, U-Boot's own tree (starfive,jh7110-eqos-5.20, one
 * starfive,jh7110-clkgen for all CRGs) numbers them its own way and has
 * no starfive,syscon, so the kernel goes by the SoC here and takes only
 * the CRGs' addresses from the tree. */
static const struct gmac_tree {
    int unit;                          /* the port's own clocks: RV_REF_AONCRG or RV_REF_SYSCRG */
    int tx, rx, rmii_rtx;              /* the transmit and receive muxes, the RMII divider, there */
    int stmmaceth, pclk;               /* the AXI and AHB clocks, there */
    int rst_axi, rst_ahb;              /* the resets, there */
    int gtxclk, ptp, gtx;              /* in the system CRG */
    long syscon; int sc_off, sc_shift; /* the interface select (when the tree has no starfive,syscon) */
    const char *crg, *refin;           /* the unit's compatible, its RMII reference input */
    int clkgen;                        /* the unit's registers in U-Boot's clkgen: sys 0, aon 2 */
} tree[2] = {
    { RV_REF_AONCRG, 5, 7, 4, 3, 2, 0, 1, 108, 109, 111, 0x17010000, 0xc, 18,
      "starfive,jh7110-aoncrg", "gmac0_rmii_refin", 2 },
    { RV_REF_SYSCRG, 105, 103, 101, 98, 97, 66, 67, 100, 102, 107, 0x13030000, 0x90, 2,
      "starfive,jh7110-syscrg", "gmac1_rmii_refin", 0 },
};

#define CLKGEN "starfive,jh7110-clkgen"

/* a CRG's registers: its own node (Linux's tree) or U-Boot's clkgen */
static long crg_base(const char *compatible, int clkgen)
{
    long b = rv_fdt_reg(compatible, 0, 0);
    return b ? b : rv_fdt_reg(CLKGEN, clkgen, 0);
}

static struct rv_ref unit_ref(int p, int id)
{
    struct rv_ref r;
    r.kind = tree[p].unit;
    r.base = crg_base(tree[p].crg, tree[p].clkgen);
    r.id = id;
    return r;
}

static struct rv_ref sys_ref(int id)
{
    struct rv_ref r;
    r.kind = RV_REF_SYSCRG;
    r.base = crg_base("starfive,jh7110-syscrg", 0);
    r.id = id;
    return r;
}

/* the port's clocks on, its mode selected, its resets released: 0; 1 for
 * port 1 on U-Boot's tree, whose phy-mode for it is not the board's (it
 * says rgmii-id on a v1.2A, whose port 1 is RMII): left alone; -1 on a
 * failure */
int rv_gmac_start(int p)
{
    int err = 0;
    if (p < 0 || p > 1 || !rv_hw.gmac[p].base) return -1;
    struct rv_gmac *g = &rv_hw.gmac[p];
    long sc, off, shift;
    int linux_tree = rv_fdt_syscon_at(g->base, "starfive,syscon", &sc, &off, &shift) == 0;
    if (!linux_tree) {
        if (p != 0 || !rv_fdt_reg(CLKGEN, 0, 0)) return 1;
        sc = tree[p].syscon;
        off = tree[p].sc_off;
        shift = tree[p].sc_shift;
    }
    if (shift < 0 || shift >= 30) return -1;
    /* transmit and receive from the interface's clocks: the RMII
     * reference for RMII, gtxclk and the PHY's receive clock for RGMII */
    struct rv_ref tx = unit_ref(p, tree[p].tx), rx = unit_ref(p, tree[p].rx);
    err |= rv_crg_parent(&tx, g->rmii ? 1 : 0);
    err |= rv_crg_parent(&rx, g->rmii ? 1 : 0);
    err |= rv_crg_clock(&tx, 1);              /* the gate before the "tx" inverter */
    struct rv_ref c[] = { unit_ref(p, tree[p].stmmaceth), unit_ref(p, tree[p].pclk),
                          sys_ref(tree[p].ptp), sys_ref(tree[p].gtx), sys_ref(tree[p].gtxclk) };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++)
        if ((i < 4 || !g->rmii) && rv_crg_clock(&c[i], 1) < 0) err = -1;
    long va = rv_io_va(sc);
    if (va) {
        unsigned int v = rv_mmio_read(va + off) & ~(7U << shift);
        rv_mmio_write(va + off, v | (g->rmii ? 4U : 1U) << shift);
    } else err = -1;
    struct rv_ref ahb = unit_ref(p, tree[p].rst_ahb), axi = unit_ref(p, tree[p].rst_axi);
    if (rv_crg_reset(&ahb, 0) < 0 || rv_crg_reset(&axi, 0) < 0) err = -1;
    if (err) {
        kprintf("gmac: port %d: a clock, reset or the interface select not found\n", p);
        return -1;
    }
    return rv_gmac_speed(p, g->rmii ? 100 : 1000);
}

/* the transmit clock for a link of speed Mb/s (10, 100, 1000) */
int rv_gmac_speed(int p, int speed)
{
    long rate = speed == 1000 ? 125000000L : speed == 100 ? 25000000L : 2500000L;
    struct rv_gmac *g = &rv_hw.gmac[p];
    struct rv_ref div;
    long parent;
    if (g->rmii) {
        struct rv_ref ref;
        if (speed == 1000) return -1;
        if ((rv_fdt_ref(tree[p].crg, "clocks", tree[p].refin, &ref) < 0 &&
             rv_fdt_ref(CLKGEN, "clocks", tree[p].refin, &ref) < 0) || ref.kind != RV_REF_FIXED) return -1;
        parent = ref.id;
        div = unit_ref(p, tree[p].rmii_rtx);
    } else {
        parent = rv_jh7110_pll_rate(0);
        div = sys_ref(tree[p].gtxclk);
    }
    if (parent <= 0 || parent % rate) return -1;
    return rv_crg_divider(&div, (int)(parent / rate));
}
#endif
