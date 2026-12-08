/* trivm: the emulator. One program, one machine per run: the balanced
 * ternary machine (trivm/, docs/ISA.md) by default, the RV64 machine
 * (rv64/, docs/ISA-RV64.md) with -m rv64. Shared by both: the user-mode
 * network gateway (slirp/); the host OS is behind host.h (host/). */
#include "host.h"
#include <string.h>
#include <stdlib.h>

int trivm_main(int argc, char **argv);   /* trivm/main.c */
int rv64_main(int argc, char **argv);    /* rv64/main.c */

int tfs_main(int argc, char **argv);   /* tfsmode.c: tools/tfs.c */

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "tfs")) return tfs_main(argc - 1, argv + 1);   /* `trivm tfs grow IMG ...` */
    host_init();
    atexit(host_drain_out);                 /* the terminal takes the last output first */
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "-m") && !strcmp(argv[i + 1], "rv64")) return rv64_main(argc, argv);
    return trivm_main(argc, argv);
}
