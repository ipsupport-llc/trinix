/* lspci - list the PCI functions in /proc/bus/pci in a short form:
 * 00:01.0 0c0330: 1b36:000d. There is no PCI name database in trinix. */
#include <stdio.h>

int main(void)
{
    FILE *f = fopen("/proc/bus/pci", "r");
    if (!f) { perror("lspci: /proc/bus/pci"); return 1; }
    char line[512], bdf[32], id[32], class[32];
    while (fgets(line, sizeof line, f)) {
        bdf[0] = id[0] = class[0] = 0;
        if (sscanf(line, "bdf=%31s id=%31s class=%31s", bdf, id, class) != 3) continue;
        printf("%s %s: %s\n", bdf, class, id);
    }
    fclose(f);
    return 0;
}
