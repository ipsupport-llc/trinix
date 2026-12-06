/* jls [-N] - the jails (jail(8)): jid, name, hostname, the IPv4 mode,
 * the processes in each and the path. Inside a jail, its own only. -N
 * gives the names alone, one a line. */
#include <sys/jail.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    int names = argc > 1 && !strcmp(argv[1], "-N");
    if (argc > 2 || (argc == 2 && !names)) {
        fprintf(stderr, "usage: jls [-N]\n");
        return 2;
    }
    struct jailinfo ji;
    if (!names) printf("   JID  Name             Hostname         IP4      Procs  Path\n");
    if (jail_get(0, 0, &ji) > 0) {                 /* inside a jail: that one */
        if (names) printf("%s\n", ji.name);
        else printf("%6ld  %-16s %-16s %-8s %5ld  %s\n", ji.jid, ji.name, ji.hostname,
                    ji.ip4 ? "disable" : "inherit", ji.nproc, ji.path);
        return 0;
    }
    for (int jid = 1; (jid = jail_get(jid, 1, &ji)) > 0; jid++) {
        if (names) printf("%s\n", ji.name);
        else printf("%6ld  %-16s %-16s %-8s %5ld  %s\n", ji.jid, ji.name, ji.hostname,
                    ji.ip4 ? "disable" : "inherit", ji.nproc, ji.path);
    }
    return 0;
}
