/* tests/rv64/usb/kmtest.c - keyboard layouts on the host: kbdmap(8)'s
 * parser on the layout files of os/share/kbdmap, and the kernel's
 * keymap.c on what they give. */
#include <stdio.h>
#include <string.h>
#include "../../../os/kernel/arch/riscv64/keymap.h"

int kbdmap_parse(const char *text, struct kbd_key *keys, int max, char *err, int errlen);

static int fails;

#define CHECK(cond, what) do { if (!(cond)) { printf("FAIL kmtest: %s\n", what); fails++; } } while (0)

static int load(const char *path, struct kbd_layout *l)
{
    static char text[65536];
    static struct kbd_key keys[KEYMAP_USAGES];
    char err[128];
    FILE *f = fopen(path, "r");
    if (!f) { printf("FAIL kmtest: %s: cannot open\n", path); fails++; return -1; }
    size_t got = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[got] = 0;
    int n = kbdmap_parse(text, keys, KEYMAP_USAGES, err, sizeof err);
    if (n < 0) { printf("FAIL kmtest: %s: %s\n", path, err); fails++; return -1; }
    return keymap_set(l, keys, n) < 0 ? (fails++, -1) : n;
}

/* the UTF-8 a string of US letters types (no Shift, no Caps Lock) */
static void typed(const struct kbd_layout *l, const char *keys, int shift, int caps, char *out)
{
    char *p = out;
    for (; *keys; keys++) {
        unsigned int cp = keymap_char(l, 0x04 + (*keys - 'a'), shift, caps);
        p += cp ? keymap_utf8(cp, p) : (*p = *keys, 1);
    }
    *p = 0;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "os/share/kbdmap";
    char path[512], out[256], err[128];
    struct kbd_layout ru;
    snprintf(path, sizeof path, "%s/ru.kbd", dir);
    int n = load(path, &ru);
    CHECK(n == 48, "ru: 48 keys");
    typed(&ru, "ghbdtn", 0, 0, out);
    CHECK(!strcmp(out, "привет"), "ru: ghbdtn types привет");
    typed(&ru, "ghbdtn", 1, 0, out);
    CHECK(!strcmp(out, "ПРИВЕТ"), "ru: with Shift, ПРИВЕТ");
    typed(&ru, "ghbdtn", 0, 1, out);
    CHECK(!strcmp(out, "ПРИВЕТ"), "ru: with Caps Lock, ПРИВЕТ");
    typed(&ru, "ghbdtn", 1, 1, out);
    CHECK(!strcmp(out, "привет"), "ru: Shift with Caps Lock, привет");
    CHECK(keymap_char(&ru, 0x35, 0, 0) == 0x451 && keymap_char(&ru, 0x35, 1, 0) == 0x401, "ru: ` is ё, Ё");
    CHECK(keymap_char(&ru, 0x20, 1, 0) == 0x2116, "ru: Shift-3 is №");
    CHECK(keymap_char(&ru, 0x20, 1, 1) == 0x2116 && keymap_char(&ru, 0x20, 0, 1) == '3',
          "ru: Caps Lock leaves the digits alone");
    CHECK(keymap_char(&ru, 0x38, 0, 0) == '.' && keymap_char(&ru, 0x38, 1, 0) == ',', "ru: / is . and ,");
    CHECK(keymap_char(&ru, 0x2c, 0, 0) == 0, "ru: space is the US layout's");
    struct kbd_layout empty;
    keymap_set(&empty, 0, 0);
    CHECK(keymap_char(&empty, 0x04, 0, 0) == 0, "an empty layout changes nothing");
    char u[4];
    CHECK(keymap_utf8(0x43f, u) == 2 && (unsigned char)u[0] == 0xd0 && (unsigned char)u[1] == 0xbf, "UTF-8 of п");
    CHECK(keymap_utf8(0x2116, u) == 3, "UTF-8 of № is 3 bytes");
    struct kbd_key keys[4];
    CHECK(kbdmap_parse("q й\n", keys, 4, err, sizeof err) < 0, "a line without SHIFTED is refused");
    CHECK(kbdmap_parse("Q й Й\n", keys, 4, err, sizeof err) < 0, "a shifted key name is refused");
    CHECK(kbdmap_parse("q й Й\nq ц Ц\n", keys, 4, err, sizeof err) < 0, "a key twice is refused");
    CHECK(kbdmap_parse("q U+0439 U+0419 caps\n# a comment\n", keys, 4, err, sizeof err) == 1 &&
          keys[0].usage == 0x14 && keys[0].plain == 0x439 && keys[0].caps, "U+XXXX and comments");
    struct kbd_key bad = { 0x70, 'x', 'X', 0 };
    CHECK(keymap_set(&empty, &bad, 1) < 0, "the kernel refuses a usage past the typing keys");
    if (!fails) printf("kmtest: the ru layout types right\n");
    return fails != 0;
}
