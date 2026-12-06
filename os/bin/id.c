/* id [-u] [user] - print user and group ids */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include <grp.h>
static char *gname(long gid) { struct group *g = getgrgid(gid); return g ? g->gr_name : "?"; }
int main(int argc, char **argv)
{
    long uid = getuid(), gid = getgid(), euid = geteuid();
    char name[64];
    int only_uid = 0, opt;
    while ((opt = getopt(argc, argv, "u")) != -1) {
        if (opt != 'u') return 1;
        only_uid = 1;
    }
    if (argc - optind > 1) {
        fprintf(stderr, "usage: id [-u] [user]\n");
        return 1;
    }
    if (optind < argc) {
        struct passwd *p = getpwnam(argv[optind]);
        if (!p) { fprintf(stderr, "id: %s: no such user\n", argv[optind]); return 1; }
        uid = euid = p->pw_uid;
        gid = p->pw_gid;
    }
    if (only_uid) {
        printf("%ld\n", euid);
        return 0;
    }
    struct passwd *p = getpwuid(uid);
    strcpy(name, p ? p->pw_name : "?");
    printf("uid=%ld(%s) gid=%ld(%s)", uid, name, gid, gname(gid));
    if (euid != uid) { p = getpwuid(euid); printf(" euid=%ld(%s)", euid, p ? p->pw_name : "?"); }
    printf("\n");
    return 0;
}
