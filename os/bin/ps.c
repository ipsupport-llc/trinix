/* ps - list processes from /proc */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

static int field(char *status, char *key, char *out, int n)
{
    int kl = (int)strlen(key);
    for (char *p = status; *p;) {
        if (!strncmp(p, key, kl) && p[kl] == ':') {
            p += kl + 1;
            while (*p == ' ' || *p == '\t') p++;
            int i = 0;
            while (*p && *p != '\n' && i < n - 1) out[i++] = *p++;
            out[i] = 0;
            return 1;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    out[0] = 0;
    return 0;
}

static int slurp(char *path, char *buf, int n)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int k = (int)fread(buf, 1, n - 1, f);
    buf[k] = 0;
    fclose(f);
    return k;
}

static int cmpint(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

int main(void)
{
    int *pids = 0, n = 0, cap = 0;      /* as many as /proc lists: the kernel's table grows */
    DIR *d = opendir("/proc");
    struct dirent *e;
    if (!d) { perror("/proc"); return 1; }
    while ((e = readdir(d)))
        if (e->d_name[0] >= '0' && e->d_name[0] <= '9') {
            if (n == cap) {
                int *np = realloc(pids, (cap = cap ? cap * 2 : 128) * sizeof(int));
                if (!np) { perror("ps"); return 1; }
                pids = np;
            }
            pids[n++] = atoi(e->d_name);
        }
    closedir(d);
    qsort(pids, n, sizeof(int), cmpint);
    printf("  PID  PPID  UID STATE   PAGES COMMAND\n");
    for (int i = 0; i < n; i++) {
        char path[64], st[1024], cmd[160], ppid[16], uid[16], state[32], pages[16];
        snprintf(path, sizeof path, "/proc/%d/status", pids[i]);
        if (!slurp(path, st, sizeof st)) continue;
        snprintf(path, sizeof path, "/proc/%d/cmdline", pids[i]);
        slurp(path, cmd, sizeof cmd);
        char *nl = strchr(cmd, '\n');
        if (nl) *nl = 0;
        field(st, "PPid", ppid, sizeof ppid);
        field(st, "Uid", uid, sizeof uid);
        field(st, "State", state, sizeof state);
        field(st, "VmPages", pages, sizeof pages);
        state[1] = 0;
        printf("%5d %5s %4s %-5s %7s %s\n", pids[i], ppid, uid, state, pages, cmd);
    }
    return 0;
}
