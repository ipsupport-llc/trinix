/* progname.c - __progname, the basename of argv[0], for err(3) and
 * BSD programs; crt0 calls __init_progname before main. */
#include <string.h>

char *__progname = "";

void __init_progname(char *argv0)
{
    char *p;

    if (!argv0) {
        __progname = (char *)"";
        return;
    }
    p = strrchr(argv0, '/');
    __progname = p && p[1] ? p + 1 : argv0;
}
