/* kbdmap - keyboard layouts for USB keyboards (kbdmap(8)).
 *
 *   kbdmap [-s SWITCH] LAYOUT [LAYOUT2]   load one layout, or two to
 *                                          switch between
 *   kbdmap -s SWITCH                       only the switch: alt+shift,
 *                                          ctrl+shift, capslock or none
 *   kbdmap -n 1|2                          use the first or second layout
 *   kbdmap -q                              which one is in use: 1 or 2
 *   kbdmap -l                              the layouts in /usr/share/kbdmap
 *
 * LAYOUT is a name, /usr/share/kbdmap/NAME.kbd, or a path. `us` is the
 * kernel's own layout; any other file names what its keys give instead.
 * A layout file is text, a key a line:
 *
 *     KEY  CHAR  SHIFTED  [caps]
 *
 * KEY is the key's character in the US layout, unshifted (a..z, 0..9,
 * - = [ ] \ ; ' ` , . /), or `iso` for the key beside left Shift on ISO
 * keyboards; CHAR and SHIFTED are a character (UTF-8) or U+XXXX; `caps`
 * makes Caps Lock act as Shift on the key (letters). A line starting
 * with # is a comment. Keys a file does not name keep the US layout's
 * characters, and Ctrl and Alt always work on those.
 *
 * The layouts go to the kernel with KBD_SETMAP on /dev/console (the
 * keyboards are the machine's, whichever terminal they type into);
 * root only. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "../kernel/arch/riscv64/keymap.h"

#define DIR_MAPS "/usr/share/kbdmap"

/* the HID usage of a key named by its US character, or 0 */
static unsigned int usage_of(const char *name)
{
    static const char punct[] = "-=[]\\#;'`,./";      /* 0x2d..0x38 */
    if (!strcmp(name, "iso")) return 0x64;
    if (strlen(name) != 1) return 0;
    char c = name[0];
    if (c >= 'a' && c <= 'z') return 0x04 + (unsigned int)(c - 'a');
    if (c >= '1' && c <= '9') return 0x1e + (unsigned int)(c - '1');
    if (c == '0') return 0x27;
    const char *p = strchr(punct, c);
    if (p && c != '#') return 0x2d + (unsigned int)(p - punct);
    return 0;
}

/* one character: a UTF-8 sequence that is the whole token, or U+XXXX;
 * 0 when it is neither */
static unsigned int char_of(const char *t)
{
    if ((t[0] == 'U' || t[0] == 'u') && t[1] == '+' && t[2]) {
        char *end;
        unsigned long v = strtoul(t + 2, &end, 16);
        return *end || v > 0x10ffff ? 0 : (unsigned int)v;
    }
    const unsigned char *s = (const unsigned char *)t;
    unsigned int cp;
    int n;
    if (s[0] < 0x80) { cp = s[0]; n = 1; }
    else if ((s[0] & 0xe0) == 0xc0) { cp = s[0] & 0x1f; n = 2; }
    else if ((s[0] & 0xf0) == 0xe0) { cp = s[0] & 0x0f; n = 3; }
    else if ((s[0] & 0xf8) == 0xf0) { cp = s[0] & 0x07; n = 4; }
    else return 0;
    for (int i = 1; i < n; i++) {
        if ((s[i] & 0xc0) != 0x80) return 0;
        cp = cp << 6 | (s[i] & 0x3f);
    }
    return s[n] || cp < 0x20 ? 0 : cp;
}

/* a layout file's text into keys: the count, or -1 with the reason in err */
int kbdmap_parse(const char *text, struct kbd_key *keys, int max, char *err, int errlen)
{
    int n = 0, line = 0;
    const char *p = text;
    while (*p) {
        char buf[256], *tok[5];
        int nt = 0;
        size_t len = strcspn(p, "\n");
        line++;
        if (len >= sizeof buf) { snprintf(err, errlen, "line %d: too long", line); return -1; }
        memcpy(buf, p, len);
        buf[len] = 0;
        p += len + (p[len] == '\n');
        char *s = buf;
        while (*s == ' ' || *s == '\t' || *s == '\r') s++;
        if (!*s || *s == '#') continue;
        for (char *t = strtok(s, " \t\r"); t && nt < 5; t = strtok(0, " \t\r")) tok[nt++] = t;
        if (nt < 3 || nt > 4 || (nt == 4 && strcmp(tok[3], "caps"))) {
            snprintf(err, errlen, "line %d: KEY CHAR SHIFTED [caps]", line);
            return -1;
        }
        unsigned int u = usage_of(tok[0]), a = char_of(tok[1]), b = char_of(tok[2]);
        if (!u) { snprintf(err, errlen, "line %d: no key %s", line, tok[0]); return -1; }
        if (!a || !b) { snprintf(err, errlen, "line %d: not one character", line); return -1; }
        for (int i = 0; i < n; i++)
            if (keys[i].usage == u) { snprintf(err, errlen, "line %d: key %s again", line, tok[0]); return -1; }
        if (n == max) { snprintf(err, errlen, "line %d: too many keys", line); return -1; }
        keys[n].usage = u;
        keys[n].plain = a;
        keys[n].shifted = b;
        keys[n].caps = nt == 4;
        n++;
    }
    return n;
}

#ifndef KBDMAP_NO_MAIN
static void usage(void)
{
    fprintf(stderr, "usage: kbdmap [-s alt+shift|ctrl+shift|capslock|none] LAYOUT [LAYOUT2]\n"
                    "       kbdmap -s SWITCH | -n 1|2 | -q | -l\n");
    exit(2);
}

static int console(void)
{
    int fd = open("/dev/console", O_RDWR | O_NOCTTY);
    if (fd < 0) { perror("kbdmap: /dev/console"); exit(1); }
    return fd;
}

static void load(int fd, long slot, const char *name)
{
    static struct kbd_key keys[KEYMAP_USAGES];
    struct kbd_map m = { slot, 0, (long)keys };
    if (strcmp(name, "us")) {
        char path[512];
        if (strchr(name, '/')) snprintf(path, sizeof path, "%s", name);
        else snprintf(path, sizeof path, DIR_MAPS "/%s.kbd", name);
        FILE *f = fopen(path, "r");
        if (!f) { fprintf(stderr, "kbdmap: %s: %s\n", path, strerror(errno)); exit(1); }
        static char text[65536];
        size_t got = fread(text, 1, sizeof text - 1, f);
        fclose(f);
        text[got] = 0;
        char err[128];
        int n = kbdmap_parse(text, keys, KEYMAP_USAGES, err, sizeof err);
        if (n < 0) { fprintf(stderr, "kbdmap: %s: %s\n", path, err); exit(1); }
        m.count = n;
    }
    if (ioctl(fd, KBD_SETMAP, &m) < 0) { perror("kbdmap"); exit(1); }
}

static long switch_of(const char *s)
{
    if (!strcmp(s, "alt+shift")) return KBD_SWITCH_ALT_SHIFT;
    if (!strcmp(s, "ctrl+shift")) return KBD_SWITCH_CTRL_SHIFT;
    if (!strcmp(s, "capslock")) return KBD_SWITCH_CAPSLOCK;
    if (!strcmp(s, "none")) return KBD_SWITCH_NONE;
    usage();
    return 0;
}

int main(int argc, char **argv)
{
    int i = 1;
    long sw = -1;
    if (argc == 2 && !strcmp(argv[1], "-l")) {
        DIR *d = opendir(DIR_MAPS);
        struct dirent *e;
        printf("us\n");
        while (d && (e = readdir(d))) {
            size_t n = strlen(e->d_name);
            if (n > 4 && !strcmp(e->d_name + n - 4, ".kbd") && strcmp(e->d_name, "us.kbd"))
                printf("%.*s\n", (int)(n - 4), e->d_name);
        }
        if (d) closedir(d);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "-q")) {
        long n;
        if (ioctl(console(), KBD_GETSTATE, &n) < 0) { perror("kbdmap"); return 1; }
        printf("%ld\n", n + 1);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "-n")) {
        if (strcmp(argv[2], "1") && strcmp(argv[2], "2")) usage();
        if (ioctl(console(), KBD_SELECT, (long)(argv[2][0] - '1')) < 0) { perror("kbdmap"); return 1; }
        return 0;
    }
    if (i + 1 < argc && !strcmp(argv[i], "-s")) { sw = switch_of(argv[i + 1]); i += 2; }
    if (argc - i > 2 || (argc == i && sw < 0)) usage();
    int fd = console();
    if (argc > i) {
        load(fd, 0, argv[i]);
        load(fd, 1, argc - i == 2 ? argv[i + 1] : "us");
        if (ioctl(fd, KBD_SELECT, 0L) < 0) { perror("kbdmap"); return 1; }
    }
    if (sw >= 0 && ioctl(fd, KBD_SETSWITCH, sw) < 0) { perror("kbdmap"); return 1; }
    return 0;
}
#endif
