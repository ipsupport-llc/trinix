/* fbcon.c - the pixels behind the screen's terminals (vt.c): an 8x16
 * font painted into a framebuffer, with two controllers behind it.
 *
 * On the VisionFive 2, the JH7110's Verisilicon DC8200 scanning RAM out
 * through its Innosilicon HDMI transmitter at 1920x1080 and 60 Hz.
 * Nothing is left on by the firmware, so this brings the whole path up
 * from the device tree: the VOUT power domain, the clocks and resets of
 * the controller and the transmitter (jh7110crg.c), the transmitter's
 * PLLs and drivers, then the controller's timing and framebuffer. The
 * register values follow the vendor's boot loader, the only description
 * of these blocks there is.
 *
 * Under QEMU, bochs-display (-device bochs-display): a PCI framebuffer
 * with the Bochs VBE registers, 1024x768, so the suites see the same
 * terminals (QEMU's screendump) without the board.
 *
 * Either way scrolling moves the scan-out start (see scr). fb=0 on the
 * command line leaves the display off; fb=1 scans PCI for a display when
 * nothing else has (USB does, unless usb=0). */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "dma.h"

#define DC_COMPAT "verisilicon,dc8200"
#define HDMI_COMPAT "inno,hdmi"
#define VOUTCRG_COMPAT "starfive,jh7110-voutcrg"

/* the CEA-861 1080p60 mode (VIC 16): 148.5 MHz */
static const struct mode {
    int hdisplay, hsync_start, hsync_end, htotal;
    int vdisplay, vsync_start, vsync_end, vtotal;
    int hsync_positive, vsync_positive, vic;
} mode = { 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 16 };

#define PIXEL_HZ 148500000L
#define FONT_W 8
#define FONT_H 16
#define BPP 4

static long dc, hdmi;                   /* registers: the DC8200's upper block, the HDMI TX */
static long stride;                     /* bytes a pixel row, for the controller's registers */

static void wait_us(long us)
{
    long end = rv_time() + us * rv_hw.timebase / 1000000;
    while (rv_time() < end) {}
}

/* ---- the HDMI transmitter: byte registers at 4-byte strides ---- */

static unsigned int hdmi_rd(int reg) { return rv_mmio_read(hdmi + 4 * reg); }
static void hdmi_wr(int reg, unsigned int v) { rv_mmio_write(hdmi + 4 * reg, v); }

#define HDMI_STATUS 0xc8
#define HDMI_HOTPLUG 0x80
#define HDMI_PHY_POWER 0x00             /* 0x61 on, 0x63 off */
#define HDMI_PRE_PLL 0x1a0              /* bit 0: powered down */
#define HDMI_PRE_PLL_LOCK 0x1a9
#define HDMI_POST_PLL 0x1aa
#define HDMI_POST_PLL_LOCK 0x1af

static int wait_bit(int reg, unsigned int bit)
{
    for (int i = 0; i < 100000; i++) {
        if (hdmi_rd(reg) & bit) return 0;
        wait_us(1);
    }
    return -1;
}

/* the PLLs for a 148.5 MHz pixel clock from the 24 MHz reference: the
 * pre-PLL makes the pixel clock, the post-PLL the TMDS clock */
static const unsigned short pll_1080p[][2] = {
    { 0x1a0, 0x01 }, { 0x1aa, 0x0f }, { 0x1a1, 0x01 }, { 0x1a2, 0xf0 },
    { 0x1a3, 0x63 }, { 0x1a4, 0x15 }, { 0x1a5, 0x41 }, { 0x1a6, 0x42 },
    { 0x1ab, 0x01 }, { 0x1ac, 0x14 }, { 0x1ad, 0x01 }, { 0x1aa, 0x0e },
    { 0x1a0, 0x00 },
};

static int hdmi_start(void)
{
    hdmi_wr(0x1b0, hdmi_rd(0x1b0) | 0x04);
    hdmi_wr(0x1cc, 0x0f);
    hdmi_wr(HDMI_PRE_PLL, hdmi_rd(HDMI_PRE_PLL) & ~1U);
    hdmi_wr(HDMI_POST_PLL, hdmi_rd(HDMI_POST_PLL) & ~1U);
    int lock = wait_bit(HDMI_PRE_PLL_LOCK, 1) | wait_bit(HDMI_POST_PLL_LOCK, 1);
    hdmi_wr(0x1b4, 0x07);               /* LDOs on */
    hdmi_wr(0x1be, 0x70);               /* serializers on */
    hdmi_wr(HDMI_PHY_POWER, 0x63);
    for (unsigned i = 0; i < sizeof pll_1080p / sizeof pll_1080p[0]; i++)
        hdmi_wr(pll_1080p[i][0], pll_1080p[i][1]);
    /* the transmitter: RGB in and out, the AVI frame's VIC, normal mode */
    hdmi_wr(0x9f, 0x06);
    hdmi_wr(0xa0, 0x82);
    hdmi_wr(0xa2, 0x0d);
    hdmi_wr(0xa3, 0x00);
    hdmi_wr(0xa4, 0x00);
    hdmi_wr(0xa5, 0x08);
    hdmi_wr(0xa6, 0x70);
    hdmi_wr(0xa7, mode.vic);
    hdmi_wr(0xc9, 0x10);
    hdmi_wr(HDMI_PHY_POWER, 0x61);
    hdmi_wr(0x1b2, 0x8f);               /* TMDS drivers on */
    wait_us(50000);
    hdmi_wr(0xce, 0x00);                /* data sync */
    hdmi_wr(0xce, 0x01);
    lock |= wait_bit(HDMI_PRE_PLL_LOCK, 1) | wait_bit(HDMI_POST_PLL_LOCK, 1);
    return lock;
}

/* ---- the display controller ---- */

static void dc_wr(int off, unsigned int v) { rv_mmio_write(dc + off, v); }
static unsigned int dc_rd(int off) { return rv_mmio_read(dc + off); }

#define DC_FB_ADDRESS 0x1400
#define DC_FB_STRIDE 0x1408
#define DC_PANEL_CONFIG 0x1418
#define DC_H_DISPLAY 0x1430
#define DC_H_SYNC 0x1438
#define DC_V_DISPLAY 0x1440
#define DC_V_SYNC 0x1448
#define DC_FB_CONFIG 0x1518
#define DC_FB_SIZE 0x1810
#define DC_PANEL_START 0x1ccc
#define DC_FB_CONFIG_EX 0x1cc0
#define DC_FB_COMMIT (1U << 12)          /* self-clearing: take the new framebuffer registers */
#define DC_REVISION 0x0024
#define DC_CHIP_CID 0x0030
#define SYNC_ENABLE (1U << 30)
#define SYNC_NEGATIVE (1U << 31)

static unsigned int sync_reg(int start, int end, int positive)
{
    return (positive ? 0 : SYNC_NEGATIVE) | SYNC_ENABLE | (unsigned int)end << 15 | (unsigned int)start;
}

static void dc_start(long fb_pa)
{
    unsigned int size = (unsigned int)mode.vdisplay << 16 | (unsigned int)mode.hdisplay;
    dc_wr(0x0014, 0xc0001fff);
    dc_wr(0x1cc0, 0x00002000);
    dc_wr(0x1800, 0x00000000);
    dc_wr(0x24d8, 0x00000000);
    dc_wr(0x24e0, size);
    dc_wr(DC_FB_SIZE, size);
    dc_wr(DC_FB_ADDRESS, (unsigned int)fb_pa);
    dc_wr(DC_FB_STRIDE, (unsigned int)stride);
    dc_wr(0x1ce8, 0x00000f61);
    dc_wr(0x2510, 0x00002042);
    dc_wr(0x2508, 0x808a3156);
    dc_wr(0x2500, 0x8008e1b2);
    dc_wr(DC_FB_CONFIG, 0x18000000);    /* ARGB8888, linear */
    dc_wr(0x1cc0, 0x00003000);
    static const unsigned int table[4] = { 1, 2, 0xc, 0xd };
    for (int i = 0; i < 4; i++) {
        dc_wr(0x1540 + 4 * i, 0x00060000);
        dc_wr(0x2540 + 4 * i, table[i]);
        dc_wr(0x1540 + 4 * i, 0x80060000);
    }
    dc_wr(0x2518, 0x00000001);
    dc_wr(0x1a28, 0x00000000);
    dc_wr(DC_H_DISPLAY, (unsigned int)mode.htotal << 16 | (unsigned int)mode.hdisplay);
    dc_wr(DC_H_SYNC, sync_reg(mode.hsync_start, mode.hsync_end, mode.hsync_positive));
    dc_wr(DC_V_DISPLAY, (unsigned int)mode.vtotal << 16 | (unsigned int)mode.vdisplay);
    dc_wr(DC_V_SYNC, sync_reg(mode.vsync_start, mode.vsync_end, mode.vsync_positive));
    dc_wr(0x14b0, 0x00000000);
    dc_wr(0x1cd0, 0x000000d2);
    dc_wr(0x14b8, 0x00000005);
    dc_wr(0x14d0, 0x00000052);
    dc_wr(0x1528, 0x00000000);          /* the clear colour: black */
    dc_wr(DC_PANEL_CONFIG, 0x00001111); /* data, DE and clock enabled */
    dc_wr(0x1410, 0x00000000);
    dc_wr(0x2518, 0x00000000);
    dc_wr(0x1468, 0x00200024);
    dc_wr(0x1484, 0x00000000);
    dc_wr(0x1468, 0x00200024);
    dc_wr(0x24e8, 0x00000c24);
    dc_wr(0x24fc, 0x00000000);
    dc_wr(0x24e8, 0x00000c24);
    dc_wr(DC_PANEL_START, 0x00000001);
}

/* ---- power, clocks and resets, all named by the device tree ---- */

static int ref(const char *compat, const char *list, const char *name, struct rv_ref *r)
{
    if (rv_fdt_ref(compat, list, name, r) == 0) return 0;
    kprintf("fb: no %s %s in the device tree\n", name ? name : list, list);
    return -1;
}

static int clock_on(const char *compat, const char *name)
{
    struct rv_ref r;
    if (ref(compat, "clocks", name, &r) < 0) return -1;
    if (rv_crg_clock(&r, 1) == 0) return 0;
    kprintf("fb: clock %s: no such unit\n", name);
    return -1;
}

static int reset_release(const char *compat, const char *name)
{
    struct rv_ref r;
    if (ref(compat, "resets", name, &r) < 0) return -1;
    if (rv_crg_reset(&r, 0) == 0) return 0;
    kprintf("fb: reset %s stays asserted\n", name);
    return -1;
}

static int power_up(void)
{
    struct rv_ref r;
    if (ref(VOUTCRG_COMPAT, "power-domains", 0, &r) < 0) return -1;
    if (rv_pmu_on(&r) < 0) { kprintf("fb: the VOUT power domain stays off\n"); return -1; }
    int err = 0;
    /* the bus side in the system CRG, then the VOUT CRG's own */
    err |= clock_on(DC_COMPAT, "noc_disp");
    err |= reset_release(DC_COMPAT, "rst_noc_disp");
    err |= clock_on(DC_COMPAT, "vout_src");
    err |= clock_on(DC_COMPAT, "top_vout_axi");
    err |= clock_on(DC_COMPAT, "top_vout_ahb");
    err |= clock_on(VOUTCRG_COMPAT, "vout_top_hdmitx0_mclk");
    err |= reset_release(DC_COMPAT, "rst_vout_src");
    /* pixel clock 0 from the divider of PLL2 (vout_src): 148.5 MHz */
    struct rv_ref pix, div;
    long pll2 = rv_jh7110_pll_rate(2);
    int n = pll2 > 0 ? (int)((pll2 + PIXEL_HZ / 2) / PIXEL_HZ) : 0;
    kprintf("fb: PLL2 %ld Hz, pixel clock divider %d\n", pll2, n);
    if (n < 1 || n > 63 || ref(DC_COMPAT, "clocks", "dc8200_pix0", &div) < 0 ||
        ref(DC_COMPAT, "clocks", "pix_clk", &pix) < 0) return -1;
    err |= rv_crg_divider(&div, n);
    err |= rv_crg_parent(&pix, 0);
    err |= clock_on(DC_COMPAT, "pix_clk");
    err |= clock_on(DC_COMPAT, "vout_pix1");
    err |= clock_on(DC_COMPAT, "axi_clk");
    err |= clock_on(DC_COMPAT, "core_clk");
    err |= clock_on(DC_COMPAT, "vout_ahb");
    err |= clock_on(DC_COMPAT, "vout_top_lcd");
    err |= clock_on(HDMI_COMPAT, "sysclk");
    err |= clock_on(HDMI_COMPAT, "mclk");
    err |= clock_on(HDMI_COMPAT, "bclk");
    err |= reset_release(DC_COMPAT, "rst_axi");
    err |= reset_release(DC_COMPAT, "rst_ahb");
    err |= reset_release(DC_COMPAT, "rst_core");
    err |= reset_release(HDMI_COMPAT, "hdmi_tx");
    return err;
}

/* ---- the picture: cells painted for vt.c ---- */

static const unsigned int palette[16] = {
    0x000000, 0xaa0000, 0x00aa00, 0xaa5500, 0x0000aa, 0xaa00aa, 0x00aaaa, 0xaaaaaa,
    0x555555, 0xff5555, 0x55ff55, 0xffff55, 0x5555ff, 0xff55ff, 0x55ffff, 0xffffff,
};

/* The buffer is a ring of rows + 1 text rows, held twice over: screen
 * row y is ring row (top + y) % ring in both halves, and the controller
 * scans out from ring row top. A scroll moves top and the scan-out
 * address, so no pixels move. Screen row "rows", the spare, stays blank:
 * it is the part row below the last whole one (1080 = 67.5 * 16). */
static struct {
    unsigned int *fb;                   /* the kernel's pointer to the pixels */
    long pa;                            /* their address for the controller */
    long stride;                        /* bytes a pixel row */
    int width, height, cols, rows, ring, top;
    int cached;                         /* the CPU caches the pixels: write them back (the board) */
    void (*origin)(long off);           /* scan out from byte off of the buffer */
} scr;

static void flush(void *p, long len) { if (scr.cached) rv_dma_sync((unsigned long)p, len); }

static unsigned int *pixel_row(int y, int r, int half)
{
    long row = (scr.top + y) % scr.ring + (long)half * scr.ring;
    return scr.fb + (row * FONT_H + r) * (scr.stride / BPP);
}

/* trc does not optimize: the hot loop takes its row address once a cell
 * (no modulo a pixel row) and writes the eight pixels of a glyph row
 * from a table of their colours */
static void paint_cell(int x, int y, unsigned int cell, int with_cursor)
{
    if (x < 0 || y < 0 || x >= scr.cols || y >= scr.rows) return;
    const unsigned char *g = vt_glyph(VT_CP(cell));
    unsigned int c[2];
    c[0] = palette[VT_BG(cell)];
    c[1] = palette[VT_FG(cell)];
    long words = scr.stride / BPP, ring_row = (scr.top + y) % scr.ring;
    int last = VT_UL(cell) ? FONT_H - 1 : FONT_H, from_cursor = with_cursor ? FONT_H - 2 : FONT_H;
    for (int half = 0; half < 2; half++) {
        unsigned int *p = scr.fb + ((ring_row + (long)half * scr.ring) * FONT_H) * words + x * FONT_W;
        unsigned int *first = p;
        for (int r = 0; r < FONT_H; r++, p += words) {
            unsigned int bits = r >= last || r >= from_cursor ? 0xff : g[r];
            p[0] = c[bits >> 7 & 1];
            p[1] = c[bits >> 6 & 1];
            p[2] = c[bits >> 5 & 1];
            p[3] = c[bits >> 4 & 1];
            p[4] = c[bits >> 3 & 1];
            p[5] = c[bits >> 2 & 1];
            p[6] = c[bits >> 1 & 1];
            p[7] = c[bits & 1];
        }
        if (scr.cached)                 /* the 16 rows of the cell, one fence pair */
            rv_dma_sync_rows((unsigned long)first, scr.stride, FONT_H, FONT_W * BPP);
    }
}

static void op_draw(int x, int y, unsigned int cell) { paint_cell(x, y, cell, 0); }
static void op_cursor(int x, int y, unsigned int cell, int on) { paint_cell(x, y, cell, on); }

static void clear_row(int y)
{
    for (int half = 0; half < 2; half++)
        for (int r = 0; r < FONT_H; r++) {
            unsigned int *p = pixel_row(y, r, half);
            for (int x = 0; x < scr.width; x++) p[x] = 0;
            flush(p, scr.width * BPP);
        }
}

static int op_scroll_up(void)
{
    scr.top = (scr.top + 1) % scr.ring;
    scr.origin((long)scr.top * FONT_H * scr.stride);
    clear_row(scr.rows);                /* the old top row is the spare now */
    return 1;
}

static void op_clear(void)
{
    long words = scr.stride / BPP * 2 * scr.ring * FONT_H;
    for (long i = 0; i < words; i++) scr.fb[i] = 0;
    flush(scr.fb, words * BPP);
    scr.top = 0;
    scr.origin(0);
}

static const struct vt_ops fb_ops = { op_draw, op_scroll_up, op_cursor, op_clear };

static void layout(int width, int height, long stride)
{
    scr.width = width;
    scr.height = height;
    scr.stride = stride;
    scr.cols = width / FONT_W;
    scr.rows = height / FONT_H;
    scr.ring = scr.rows + 1;
}

/* ---- the board: DC8200 + HDMI ---- */

static void dc_origin(long off)
{
    dc_wr(DC_FB_ADDRESS, (unsigned int)(scr.pa + off));
    dc_wr(DC_FB_CONFIG_EX, dc_rd(DC_FB_CONFIG_EX) | DC_FB_COMMIT);
}

static int dc8200_start(void)
{
    /* register offsets count from the first block (the vendor's "hi"),
     * which the second block of the binding continues */
    long dc_pa = rv_fdt_reg(DC_COMPAT, 0, 0), hdmi_pa = rv_fdt_reg(HDMI_COMPAT, 0, 0);
    if (!dc_pa || !hdmi_pa) return -1;
    dc = rv_io_va(dc_pa);
    hdmi = rv_io_va(hdmi_pa);
    if (!dc || !hdmi) { kprintf("fb: no I/O slot for the display\n"); return -1; }
    if (power_up() < 0) { kprintf("fb: display power-up failed\n"); return -1; }
    kprintf("fb: dc8200 revision %x cid %x at %lx, hdmi at %lx, %s\n", dc_rd(DC_REVISION),
            dc_rd(DC_CHIP_CID), dc_pa, hdmi_pa,
            hdmi_rd(HDMI_STATUS) & HDMI_HOTPLUG ? "a monitor is connected" : "no monitor (HPD low)");
    layout(mode.hdisplay, mode.vdisplay, (long)mode.hdisplay * BPP);
    stride = scr.stride;
    long bytes = 2 * scr.stride * scr.ring * FONT_H;
    scr.fb = (unsigned int *)frames_alloc((int)((bytes + PAGE - 1) / PAGE));
    if (!scr.fb || (unsigned long)scr.fb + bytes > 0x100000000UL) {
        kprintf("fb: no framebuffer memory below 4 GiB\n");
        if (scr.fb) frames_release(scr.fb, (bytes + PAGE - 1) / PAGE);
        scr.fb = 0;
        return -1;
    }
    scr.pa = (long)scr.fb;              /* RAM is identity-mapped */
    scr.cached = 1;
    scr.origin = dc_origin;
    flush(scr.fb, bytes);               /* frames_alloc zeroed it through the cache */
    int pll = hdmi_start();
    dc_start(scr.pa);
    kprintf("fb: %dx%d@60 HDMI, %dx%d text, framebuffer at %lx%s\n", mode.hdisplay,
            mode.vdisplay, scr.cols, scr.rows, scr.pa, pll ? ", HDMI PLL not locked" : "");
    return 0;
}

/* ---- QEMU: bochs-display, a PCI framebuffer with the Bochs VBE registers ---- */

#define BOCHS_ID 0x11111234U            /* vendor 1234, device 1111 */
#define DISPI(i) (0x500 + 2 * (i))      /* 16-bit registers in BAR2 */
enum { VBE_ID, VBE_XRES, VBE_YRES, VBE_BPP, VBE_ENABLE, VBE_BANK, VBE_VIRT_WIDTH, VBE_VIRT_HEIGHT,
       VBE_X_OFFSET, VBE_Y_OFFSET, VBE_VIDEO_MEMORY_64K };
#define VBE_ENABLED 0x01
#define VBE_LFB 0x40
#define BOCHS_WIDTH 1024
#define BOCHS_HEIGHT 768

static long bochs_regs;

static void dispi_wr(int i, unsigned int v)
{
    *(volatile unsigned short *)(bochs_regs + DISPI(i)) = (unsigned short)v;
    rv_io_fence();
}

static unsigned int dispi_rd(int i)
{
    unsigned int v = *(volatile unsigned short *)(bochs_regs + DISPI(i));
    rv_io_fence();
    return v;
}

static void bochs_origin(long off) { dispi_wr(VBE_Y_OFFSET, (unsigned int)(off / scr.stride)); }

static int bochs_start(void)
{
    long fbsize = 0, regsize = 0;
    long fbpa = rv_pci_bar(BOCHS_ID, 0, &fbsize), regpa = rv_pci_bar(BOCHS_ID, 2, &regsize);
    if (!fbpa && !regpa) return -1;              /* no bochs-display */
    if (!fbpa || !regpa) { kprintf("fb: bochs-display without its BARs (%lx %lx)\n", fbpa, regpa); return -1; }
    bochs_regs = rv_pci_mmio_map(regpa, regsize);
    if (!bochs_regs) { kprintf("fb: bochs-display: no I/O slot for its registers\n"); return -1; }
    unsigned int id = dispi_rd(VBE_ID);
    layout(BOCHS_WIDTH, BOCHS_HEIGHT, (long)BOCHS_WIDTH * BPP);
    long bytes = 2 * scr.stride * scr.ring * FONT_H;
    long vram = (long)dispi_rd(VBE_VIDEO_MEMORY_64K) * 65536;
    if ((id & 0xfff0) != 0xb0c0 || bytes > fbsize || (vram && bytes > vram)) {
        kprintf("fb: bochs-display %x: %ld bytes of video memory, %ld needed\n", id, vram ? vram : fbsize, bytes);
        return -1;
    }
    scr.fb = (unsigned int *)rv_pci_mmio_map(fbpa, bytes);
    if (!scr.fb) { kprintf("fb: bochs-display: no I/O slots for %ld bytes of video memory\n", bytes); return -1; }
    scr.pa = fbpa;
    scr.cached = 0;
    scr.origin = bochs_origin;
    dispi_wr(VBE_ENABLE, 0);
    dispi_wr(VBE_BPP, 32);
    dispi_wr(VBE_XRES, BOCHS_WIDTH);
    dispi_wr(VBE_YRES, BOCHS_HEIGHT);
    dispi_wr(VBE_VIRT_WIDTH, BOCHS_WIDTH);
    dispi_wr(VBE_VIRT_HEIGHT, (unsigned int)(2 * scr.ring * FONT_H));
    dispi_wr(VBE_X_OFFSET, 0);
    dispi_wr(VBE_Y_OFFSET, 0);
    dispi_wr(VBE_ENABLE, VBE_ENABLED | VBE_LFB);
    kprintf("fb: bochs-display %dx%d, %dx%d text, framebuffer at %lx\n", BOCHS_WIDTH, BOCHS_HEIGHT,
            scr.cols, scr.rows, fbpa);
    return 0;
}

/* fb=0 turns the display off, fb=1 also scans PCI for one (QEMU with
 * usb=0; USB scans it anyway) */
static int fb_arg(const char *args)
{
    for (const char *p = args; p && *p; p++)
        if ((p == args || p[-1] == ' ') && p[0] == 'f' && p[1] == 'b' && p[2] == '=')
            return p[3] - '0';
    return -1;
}

void rv_fb_start(const char *args)
{
    int a = fb_arg(args);
    if (!rv_board || a == 0) return;
    int ok = -1;
    if (rv_fdt_reg(DC_COMPAT, 0, 0)) ok = dc8200_start();
    else {
        if (a == 1) rv_pci_init();
        ok = bochs_start();
    }
    if (ok == 0) vt_attach(scr.cols, scr.rows, &fb_ops);
}
#endif
