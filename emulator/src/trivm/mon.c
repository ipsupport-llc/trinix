/* mon.c - machine monitor: a status line on the bottom terminal row.
 *
 * Shows guest speed and load, memory and process counts (hints written
 * by the kernel), disk traffic and the emulator's own host CPU. The
 * guest gets a scroll region one row shorter than the terminal and is
 * told that size through CON_ROWS/CON_COLS. The line is drawn only
 * between guest escape sequences, so it never splits one.
 *
 * Several harts write to the console and hart 0 draws the line, so one
 * lock (mon_lock) covers all terminal output. The guest's own scroll
 * region (CSI t;b r) is tracked and kept above the line; every drawing
 * of the line sets the region again, so a terminal that lost it (a
 * reset, the alternate screen, a resize) gets it back at once.
 */
#include "vm.h"
#include <stdlib.h>
#include <string.h>

static int on, rows = 25, cols = 80;
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static int esc_state;               /* 0 text, 1 after ESC, 2 in CSI */
static char csi[32];                /* the parameters of the CSI being read */
static int ncsi;
static int rtop, rbot;              /* the guest's scroll region (0: the whole guest screen) */
static int dirty;                   /* guest cleared the screen or reset regions */
static char shown[600];             /* the line as last drawn */
static VM *mon_vm;
static double last_t, last_cpu;
static uint64_t last_steps, last_usteps, last_rd, last_wr;
static double last_wait;

/* the terminal's size; 1 if it changed */
static int get_size(void)
{
    int r, c;
    if (!host_term_size(&r, &c) || r <= 2 || c <= 20 || (r == rows && c == cols)) return 0;
    rows = r;
    cols = c;
    return 1;
}

/* the guest's region, kept above the status row */
static void region_text(char *b, size_t n)
{
    int t = rtop > 0 ? rtop : 1, bot = rbot > 0 ? rbot : rows - 1;
    if (bot > rows - 1) bot = rows - 1;
    if (t >= bot) { t = 1; bot = rows - 1; }
    snprintf(b, n, "\033[%d;%dr", t, bot);
}

void mon_lock(void) { pthread_mutex_lock(&lk); }
void mon_unlock(void) { pthread_mutex_unlock(&lk); }

void mon_init(int enable)
{
    on = enable && host_out_tty();
    if (!on) return;
    get_size();
    /* make room: scroll everything up one line, then fence the last row */
    printf("\n\033[1;%dr\033[%d;1H", rows - 1, rows - 1);
    fflush(stdout);
    last_t = clock_ms();
    last_cpu = host_cpu_ms();
}

void mon_exit(void)
{
    host_out_cooked();                       /* what follows (a crash report) gets the terminal's CR again */
    if (!on) return;
    mon_lock();
    printf("\0337\033[r\033[%d;1H\033[2K\0338\r\n", rows);
    fflush(stdout);
    on = 0;
    mon_unlock();
}

int mon_rows(void) { return on ? rows - 1 : rows; }
int mon_cols(void) { return cols; }

/* track guest output so we never draw inside an escape sequence, and
 * notice what moves the screen under the line: erasing it, a reset, the
 * guest's scroll region, the alternate screen. Called with mon_lock. */
void mon_guest_char(int64_t c)
{
    if (esc_state == 0) { if (c == 27) esc_state = 1; }
    else if (esc_state == 1) {
        esc_state = c == '[' ? 2 : 0;
        ncsi = 0;
        if (c == 'c') { rtop = rbot = 0; dirty = 2; }   /* a full reset */
    } else if (c >= 0x40 && c <= 0x7E) {
        esc_state = 0;
        csi[ncsi] = 0;
        if (c == 'J') dirty = 1;             /* erase in display */
        if (c == 'r') {                      /* the guest's scroll region */
            rtop = rbot = 0;
            if (csi[0] != '?') sscanf(csi, "%d;%d", &rtop, &rbot);
            dirty = 2;
        }
        if ((c == 'h' || c == 'l') && csi[0] == '?') dirty = 2;   /* modes: the alternate screen */
    } else if (ncsi < (int)sizeof csi - 1) csi[ncsi++] = (char)c;
}

/* called after each guest output character, with mon_lock */
void mon_after_output(void)
{
    if (on && dirty && !esc_state && mon_vm) mon_draw(mon_vm, 1);
}

static void human(char *buf, size_t n, double v)
{
    if (v >= 1e6) snprintf(buf, n, "%.1fM", v / 1e6);
    else if (v >= 1e3) snprintf(buf, n, "%.1fK", v / 1e3);
    else snprintf(buf, n, "%.0f", v);
}

void mon_tick(VM *vm, int force)
{
    if (!on) { mon_vm = vm; return; }
    if (!force && clock_ms() - last_t < 500) return;   /* cheap: no lock on most polls */
    mon_lock();
    mon_draw(vm, force);
    mon_unlock();
}

/* with mon_lock held */
void mon_draw(VM *vm, int force)
{
    mon_vm = vm;
    if (!on || esc_state) return;
    double now = clock_ms();
    if (!force && now - last_t < 500) return;
    if (get_size()) dirty = 2;             /* a resize shows at the next sample, 0.5 s at most */
    char reg[32];
    region_text(reg, sizeof reg);
    int repaint = dirty != 0;
    dirty = 0;
    if (force && now - last_t < 500) {      /* redraw the same text, no new sample */
        printf("\0337%s\033[%d;1H\033[7m%s\033[0m\0338", reg, rows, shown);
        fflush(stdout);
        return;
    }
    double dt = now - last_t;
    if (dt <= 0) dt = 1;
    double cpu = host_cpu_ms();
    Mach *m = vm->m;
    uint64_t steps = 0, usteps = 0;
    double waitms = 0;
    int on = 0;                                   /* harts running (all of them, summed) */
    for (int h = 0; h < m->nharts; h++) {
        VM *x = m->hart[h];
        if (h && !m->threaded[h]) continue;
        steps += x->steps;
        usteps += x->usteps;
        waitms += x->wait_ms;
        on++;
    }
    double mips = (steps - last_steps) / dt / 1000.0;
    double busy = 100.0 * (1.0 - (waitms - last_wait) / (dt * on));
    if (busy < 0) busy = 0;
    double usr = steps > last_steps ?
        100.0 * (usteps - last_usteps) / (double)(steps - last_steps) : 0;
    double host = 100.0 * (cpu - last_cpu) / dt;
    double rd = (m->disk_rd - last_rd) * 1000.0 / dt, wr = (m->disk_wr - last_wr) * 1000.0 / dt;
    long frames = vm->memsz / PAGE_TRYTES;
    char line[512], a[16], b[16];
    human(a, sizeof a, rd);
    human(b, sizeof b, wr);
    char mem[96] = "";
    if (m->hint_free > 0)
        snprintf(mem, sizeof mem, " | mem %ld/%ldpg | %ld procs",
                 frames - (long)m->hint_free, frames, (long)m->hint_nproc);
    char ncpu[16] = "";
    if (on > 1) snprintf(ncpu, sizeof ncpu, "x%d", on);
    int n = snprintf(line, sizeof line,
        " cpu%s %3.0f%% u%2.0f%% %4.1fMips%s | disk r%s w%s/s | host %3.0f%% ",
        ncpu, busy, usr, mips, mem, a, b, host);
    if (n > cols) n = cols;
    line[n] = 0;
    char full[600];
    snprintf(full, sizeof full, "%s%*s", line, cols - n > 0 ? cols - n : 0, "");
    if (repaint || strcmp(full, shown)) {        /* draw only when something changed */
        snprintf(shown, sizeof shown, "%s", full);
        printf("\0337%s\033[%d;1H\033[7m%s\033[0m\0338", reg, rows, shown);
        fflush(stdout);
    }
    last_t = now;
    last_cpu = cpu;
    last_steps = steps;
    last_usteps = usteps;
    last_wait = waitms;
    last_rd = m->disk_rd;
    last_wr = m->disk_wr;
}
