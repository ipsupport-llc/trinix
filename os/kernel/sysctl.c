/* sysctl.c - kernel settings: /proc/sys/<dir>/.../<name> (procfs.c
 * serves the files) and the `sysctl` command (docs/OS.md "Kernel log,
 * sysctl, statfs"). Directories nest: net.core.somaxconn is
 * /proc/sys/net/core/somaxconn. Root writes the rw ones.
 *
 * A numeric entry points at its variable and has a range; the rest are
 * read and written by name below. */
#include "kernel.h"
#include "net.h"
#include "version.h"

enum { D_KERNEL, D_VM, D_FS, D_NET, D_CORE, D_INET4, D_TCP, D_IP, D_UNIX, D_IRQ, D_HW };
struct sysdir sysdirs[] = {
    { "kernel", -1 }, { "vm", -1 }, { "fs", -1 }, { "net", -1 },
    { "core", D_NET }, { "inet4", D_NET }, { "tcp", D_INET4 }, { "ip", D_INET4 },
    { "unix", D_NET }, { "irq", D_KERNEL }, { "hw", -1 }, { 0, 0 }
};
struct sysctl sysctls[] = {
    { D_KERNEL, "ostype", 0 }, { D_KERNEL, "osrelease", 0 }, { D_KERNEL, "version", 0 },
    { D_KERNEL, "hostname", 1 }, { D_KERNEL, "core_dumps", 1 }, { D_KERNEL, "core_pattern", 1 },
    { D_KERNEL, "printk_console", 1 }, { D_KERNEL, "pid_max", 0 }, { D_KERNEL, "hz", 0 },
    { D_KERNEL, "bootargs", 0 }, { D_KERNEL, "poweroff_code", 1 }, { D_KERNEL, "runlevel", 1 },
    { D_KERNEL, "bootslot", 0 }, { D_KERNEL, "bootok", 1 }, { D_KERNEL, "basetree", 0 },
    { D_KERNEL, "image_end", 0 },
    { D_KERNEL, "heartbeat", 1 }, { D_KERNEL, "wallclock", 0, &wallclock },
    { D_KERNEL, "rtc_offset", 1 },
    { D_KERNEL, "watchdog", 1, &watchdog_enabled, 0, 1 },
    { D_KERNEL, "panic", 1, &panic_reboot, 0, 3600 },
    { D_KERNEL, "ctrlaltdel", 1, &ctrlaltdel, 0, 1 },
    { D_KERNEL, "maxfiles", 1, &maxfiles, 1, MAXFILES_CAP },
    { D_KERNEL, "openfiles", 0, &openfiles },
    { D_KERNEL, "maxlocks", 1, &maxlocks, 1, MAXFILES_CAP },
    { D_KERNEL, "nlocks", 0, &nlocks },
    { D_VM, "page_size", 0 }, { D_VM, "pages", 0 }, { D_VM, "free_pages", 0 },
    { D_FS, "block_size", 0 }, { D_FS, "blocks", 0 }, { D_FS, "free_blocks", 0 },
    { D_FS, "inodes", 0 }, { D_FS, "free_inodes", 0 }, { D_FS, "was_clean", 0 },
    { D_FS, "readonly", 0 }, { D_FS, "nr_open", 1, &nr_open, 1, NR_OPEN_CAP },
    { D_CORE, "somaxconn", 1, &somaxconn, 1, 65535 },
    { D_UNIX, "bufsize", 1, &unix_bufsize, 2187, 1594323 },
    { D_TCP, "max_conns", 1, &tcp_max_conns, 1, TCP_MAX_CONNS_CAP },
    { D_TCP, "conns", 0, &tcp_conns },
    { D_IP, "forwarding", 1, &ip_forwarding, 0, 1 },
    { D_HW, "temperature", 0 }, { D_HW, "cpu_mhz", 0, &hw_cpu_mhz }, { D_HW, "throttle", 0, &hw_throttle },
    { D_HW, "temp_passive", 1, &hw_temp_passive, 40000, 95000 },
    { D_HW, "temp_critical", 1, &hw_temp_critical, 90000, 110000 },
    { D_IRQ, "console", 1 }, { D_IRQ, "net0", 1 }, { D_IRQ, "net1", 1 }, { D_IRQ, "disk", 1 }, { D_IRQ, "usb", 1 },
    { 0, 0, 0 }
};
char khostname[65] = "trinix";
char kbootargs[128];
extern char _end[];
long heartbeat_enabled = 1;
/* the hart each device slot's interrupt goes to (kernel.irq.*, in the
 * order of IRQS_*): the console on the boot hart, the network ports and
 * the disk and USB each on another, so hart 0 does not take them all */
long irq_hart[IRQ_SLOTS] = { 0, 1, 2, 3, 3 };
static int irq_slot(struct sysctl *c)
{
    static char *names[IRQ_SLOTS] = { "console", "net0", "net1", "disk", "usb" };
    if (c->dir != D_IRQ) return -1;
    for (int k = 0; k < IRQ_SLOTS; k++) if (!kstrcmp(c->name, names[k])) return k;
    return -1;
}
/* a board's temperature sensor and CPU clock (riscv64 thermal.c): in
 * thousandths of a degree Celsius, the trip points the JH7110's */
long hw_thermal, hw_temperature, hw_cpu_mhz, hw_throttle;
long hw_temp_passive = 85000, hw_temp_critical = 100000;
long watchdog_enabled = 1;              /* a board's running watchdog (riscv64 board.c) */
long ctrlaltdel = 1;                    /* Ctrl-Alt-Del on a keyboard reboots (ctrlaltdel_request) */
long poweroff_code;                     /* init's exit code at power-off */
long runlevel;                          /* set by init */

static char *sb_;
static long sn_, scap_;

static void put(char *s) { while (*s && sn_ < scap_ - 1) sb_[sn_++] = *s++; }

static void putn(long v)
{
    char b[32];
    int i = 0, neg = v < 0;
    if (neg) v = -v;
    do { b[i++] = '0' + v % 10; v /= 10; } while (v);
    if (neg) b[i++] = '-';
    while (i > 0 && sn_ < scap_ - 1) sb_[sn_++] = b[--i];
}

/* the value of sysctl i as a line of text in buf: its length */
long sysctl_value(int i, char *buf, long cap)
{
    struct sysctl *c = &sysctls[i];
    char *n = c->name;
    sb_ = buf;
    sn_ = 0;
    scap_ = cap;
    if (c->num) {
        if (c->dir == D_TCP || c->dir == D_IP) net_config();
        long value = *c->num;
        if (c->dir == D_TCP || c->dir == D_IP) net_unlock();
        putn(value);
    }
    else if (irq_slot(c) >= 0) putn(irq_hart[irq_slot(c)]);
    else if (!kstrcmp(n, "ostype")) put("trinix");
    else if (!kstrcmp(n, "osrelease")) put(TRINIX_RELEASE);
    else if (!kstrcmp(n, "version")) put(TRINIX_BUILD);
    else if (!kstrcmp(n, "hostname")) put(khostname);
    else if (!kstrcmp(n, "core_dumps")) putn(core_dumps);
    else if (!kstrcmp(n, "core_pattern")) put(core_pattern);
    else if (!kstrcmp(n, "printk_console")) putn(printk_console);
    else if (!kstrcmp(n, "pid_max")) putn(NPROC_MAX);
    else if (!kstrcmp(n, "hz")) putn(1000 / TICK_MS);
    else if (!kstrcmp(n, "bootargs")) put(kbootargs);
    else if (!kstrcmp(n, "image_end")) putn((long)_end);   /* a kernel map's "bss ..END" (insmod) */
    else if (!kstrcmp(n, "heartbeat")) putn(heartbeat_enabled);
    else if (!kstrcmp(n, "rtc_offset")) putn(rtc_offset);
    else if (!kstrcmp(n, "temperature")) { if (hw_thermal) putn(hw_temperature); else put("-"); }
    else if (!kstrcmp(n, "poweroff_code")) putn(poweroff_code);
    else if (!kstrcmp(n, "runlevel")) putn(runlevel);
    else if (!kstrcmp(n, "bootslot")) put(bootinfo_slot());
    else if (!kstrcmp(n, "basetree")) put(fs_tree() < 0 ? "-" : fs_tree() ? "B" : "A");
    else if (!kstrcmp(n, "bootok")) putn(bootinfo_ok());
    else if (!kstrcmp(n, "was_clean")) putn(fs_was_clean);
    else if (!kstrcmp(n, "readonly")) putn(root_ro);
    else if (!kstrcmp(n, "page_size")) putn(PAGE);
    else if (!kstrcmp(n, "pages")) putn(nframes);
    else if (!kstrcmp(n, "free_pages")) putn(frames_free());
    else if (!kstrcmp(n, "block_size")) putn(BSIZE);
    else if (!kstrcmp(n, "blocks")) putn(mounts[0].sb.nblocks);
    else if (!kstrcmp(n, "free_blocks")) putn(fs_free_blocks(0));
    else if (!kstrcmp(n, "inodes")) putn(mounts[0].sb.ninodes - 1);
    else if (!kstrcmp(n, "free_inodes")) putn(fs_free_inodes(0));
    put("\n");
    return sn_;
}

/* the dotted name of sysctl i, for the log */
static void dotted(int d, char *out, long cap)
{
    if (sysdirs[d].parent >= 0) {
        dotted(sysdirs[d].parent, out, cap);
        long n = kstrlen(out);
        if (n < cap - 1) { out[n] = '.'; out[n + 1] = 0; }
    } else out[0] = 0;
    long n = kstrlen(out);
    safestrcpy(out + n, sysdirs[d].name, cap - n);
}

/* set sysctl i (root, rw: procfs checked) to the text v: 0 or -errno */
long sysctl_write(int i, char *v, long len)
{
    struct sysctl *c = &sysctls[i];
    char *name = c->name, full[96];
    long num = 0, neg = v[0] == '-', digits = 0;
    for (char *s = v + neg; *s >= '0' && *s <= '9'; s++) { num = num * 10 + *s - '0'; digits++; }
    if (neg) num = -num;
    if (c->num) {
        if (!digits || num < c->lo || num > c->hi) return -EINVAL;
        if (c->dir == D_TCP || c->dir == D_IP) net_config();
        *c->num = num;
        if (c->dir == D_TCP || c->dir == D_IP) net_unlock();
    } else if (irq_slot(c) >= 0) {
        if (!digits || neg) return -EINVAL;
        long r = arch_irq_route(irq_slot(c), (int)num);
        if (r < 0) return r;
    } else if (!kstrcmp(name, "hostname")) {
        if (len == 0 || len > 64) return -EINVAL;
        safestrcpy(khostname, v, 65);
    } else if (!kstrcmp(name, "core_pattern")) {
        if (len == 0) return -EINVAL;
        safestrcpy(core_pattern, v, MAXPATH);
    } else if (!kstrcmp(name, "core_dumps")) core_dumps = num != 0;
    else if (!kstrcmp(name, "heartbeat")) {
        if (len != 1 || (v[0] != '0' && v[0] != '1')) return -EINVAL;
        if (heartbeat_enabled != num) {
            heartbeat_enabled = num;
#if defined(__riscv) && !defined(__trinix_archcheck__)
            arch_heartbeat_set();
#endif
        }
    }
    else if (!kstrcmp(name, "poweroff_code")) { poweroff_code = num; return 0; }
    else if (!kstrcmp(name, "rtc_offset")) {         /* the RTC keeps local time: UTC + this */
        if (!digits || num < -86400 || num > 86400) return -EINVAL;
        rtc_set_offset(num);
    }
    else if (!kstrcmp(name, "runlevel")) { runlevel = num; return 0; }   /* set by init, not logged */
    else if (!kstrcmp(name, "bootok")) { if (num) bootinfo_confirm(); return 0; }
    else if (!kstrcmp(name, "printk_console")) printk_console = num != 0;
    else return -EACCES;
    dotted(c->dir, full, sizeof full);
    /* The command prints its own result. Keep the audit line in dmesg. */
    int console = printk_console;
    printk_console = 0;
    kprintf("%s.%s = %s\n", full, name, v);
    printk_console = console;
    return 0;
}
