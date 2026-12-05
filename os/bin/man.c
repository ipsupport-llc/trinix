/* man - show a manual page (man(1), the format in man(7)):
 *
 *   man [-s SECTION | SECTION] NAME...   the pages, through mdv
 *   man -k WORD...                       pages whose NAME line holds WORD (apropos)
 *   man -f NAME...                       the NAME lines of NAME's pages (whatis)
 *   man -w [-s SECTION | SECTION] NAME... where the pages are
 *   man ./FILE.md                        a page that is not installed
 *
 * A page is DIR/manS/NAME.md, Markdown with a fixed shape; DIR comes from
 * MANPATH (colon-separated) or the default path below, S from the
 * section order 1 8 2 3 4 5 6 7 9. A name with no file of its own is
 * found in the NAME lines ("## NAME", then "ls, dir - text"), so a page
 * can describe several names (getuid, geteuid, ...). There is no index:
 * -k and -f read the NAME lines of every page.
 *
 * The pages are shown by mdv, which lays Markdown out for the terminal
 * and pages it, or prints the laid-out text when the output is not a
 * terminal (MANWIDTH columns, 80 by default). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

/* the base's pages, the packages' (docs/PKG.md: links under /pkg/share),
 * the machine owner's */
#define DEFPATH "/usr/share/man:/pkg/share/man:/usr/local/share/man"
#define MAXDIRS 16

static char *sections[] = { "1", "8", "2", "3", "4", "5", "6", "7", "9", 0 };
static char *dirs[MAXDIRS];
static int ndirs;
static char **found;                    /* the pages to show, as many as NAMEs */
static int nfound;

static void usage(void)
{
    fprintf(stderr, "usage: man [-s SECTION | SECTION] NAME...\n"
                    "       man -k WORD...   (apropos)\n"
                    "       man -f NAME...   (whatis)\n"
                    "       man -w [-s SECTION | SECTION] NAME...\n");
    exit(2);
}

static void setpath(void)
{
    char *p = getenv("MANPATH");
    if (!p || !*p) p = DEFPATH;
    p = strdup(p);
    while (p && ndirs < MAXDIRS) {
        char *c = strchr(p, ':');
        if (c) *c++ = 0;
        if (*p) dirs[ndirs++] = p;
        p = c;
    }
}

static int isfile(char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* the NAME line of a page: the first line with text after "## NAME";
 * line gets it, the names part (before " - ") ends at *dash */
static int nameline(char *path, char *line, int max, char **dash)
{
    FILE *f = fopen(path, "r");
    int in = 0, ok = 0;
    if (!f) return 0;
    for (int n = 0; n < 40 && fgets(line, max, f); n++) {
        char *e = line + strlen(line);
        while (e > line && (e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\r')) *--e = 0;
        if (!strcmp(line, "## NAME")) { in = 1; continue; }
        if (in && line[0]) {
            *dash = strstr(line, " - ");
            ok = *dash != 0;
            break;
        }
    }
    fclose(f);
    return ok;
}

/* is name one of the comma-separated names in s..end? */
static int names_has(char *s, char *end, char *name)
{
    int n = (int)strlen(name);
    while (s < end) {
        while (s < end && (*s == ' ' || *s == ',')) s++;
        char *w = s;
        while (s < end && *s != ',' && *s != ' ') s++;
        if (s - w == n && !strncmp(w, name, n)) return 1;
    }
    return 0;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int holds(char *s, char *word)
{
    int n = (int)strlen(word);
    for (; *s; s++) {
        int k = 0;
        while (k < n && s[k] && lower(s[k]) == lower(word[k])) k++;
        if (k == n) return 1;
    }
    return 0;
}

static int cmpstr(const void *a, const void *b) { return strcmp(*(char **)a, *(char **)b); }

/* every page of a section directory, sorted */
static int pages(char *dir, char ***out)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0, cap = 64;
    char **v = malloc(cap * sizeof *v);
    if (!d) { *out = v; return 0; }
    while ((e = readdir(d))) {
        int l = (int)strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 4 || strcmp(e->d_name + l - 3, ".md")) continue;
        if (n == cap) v = realloc(v, (cap *= 2) * sizeof *v);
        v[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(v, n, sizeof *v, cmpstr);
    *out = v;
    return n;
}

/* mode 'k': NAME lines holding word; 'f': NAME lines naming it; 'a':
 * the first page naming it (section sect, or any), into path */
static int scan(int mode, char *word, char *sect, char *path, int max)
{
    int hits = 0;
    for (int s = 0; sections[s]; s++) {
        if (sect && strcmp(sect, sections[s])) continue;
        for (int i = 0; i < ndirs; i++) {
            char dir[256], file[512], line[512], *dash;
            char **v;
            snprintf(dir, sizeof dir, "%s/man%s", dirs[i], sections[s]);
            int n = pages(dir, &v);
            for (int k = 0; k < n; k++) {
                snprintf(file, sizeof file, "%s/%s", dir, v[k]);
                if (!nameline(file, line, sizeof line, &dash)) continue;
                int hit = mode == 'k' ? holds(line, word) : names_has(line, dash, word);
                if (!hit) continue;
                hits++;
                if (mode == 'a') {
                    snprintf(path, max, "%s", file);
                    for (; k < n; k++) free(v[k]);
                    free(v);
                    return 1;
                }
                *dash = 0;                          /* "ls, dir(1) - text" */
                printf("%s(%s) - %s\n", line, sections[s], dash + 3);
            }
            for (int k = 0; k < n; k++) free(v[k]);
            free(v);
        }
    }
    return hits;
}

/* the page for name: its own file first, in section order, then the
 * NAME lines */
static int lookup(char *name, char *sect, char *path, int max)
{
    if (strchr(name, '/')) {
        snprintf(path, max, "%s", name);
        return isfile(path);
    }
    for (int s = 0; sections[s]; s++) {
        if (sect && strcmp(sect, sections[s])) continue;
        for (int i = 0; i < ndirs; i++) {
            snprintf(path, max, "%s/man%s/%s.md", dirs[i], sections[s], name);
            if (isfile(path)) return 1;
        }
    }
    return scan('a', name, sect, path, max);
}

static int issection(char *s)
{
    for (int i = 0; sections[i]; i++)
        if (!strcmp(s, sections[i])) return 1;
    return 0;
}

int main(int argc, char **argv)
{
    int i = 1, mode = 0, r = 0;
    char *sect = 0;
    setpath();
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (!strcmp(argv[i], "--")) { i++; break; }
        if (!strcmp(argv[i], "-k") || !strcmp(argv[i], "-f") || !strcmp(argv[i], "-w")) mode = argv[i][1];
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) sect = argv[++i];
        else usage();
    }
    if (!sect && mode != 'k' && mode != 'f' && i + 1 < argc && issection(argv[i])) sect = argv[i++];
    if (i >= argc) usage();
    if (mode == 'k' || mode == 'f') {
        for (; i < argc; i++)
            if (!scan(mode, argv[i], 0, 0, 0)) {
                fprintf(stderr, "%s: nothing appropriate\n", argv[i]);
                r = 1;
            }
        return r;
    }
    for (; i < argc; i++) {
        char path[512];
        if (!lookup(argv[i], sect, path, sizeof path)) {
            if (sect) fprintf(stderr, "No entry for %s in section %s of the manual\n", argv[i], sect);
            else fprintf(stderr, "No manual entry for %s\n", argv[i]);
            r = 1;
            continue;
        }
        if (mode == 'w') printf("%s\n", path);
        else {
            if (!found && !(found = malloc((argc + 1) * sizeof *found))) { perror("man"); return 1; }
            if (!(found[nfound++] = strdup(path))) { perror("man"); return 1; }
        }
    }
    if (mode == 'w' || !nfound) return r;
    /* mdv [-w N] PAGE...: on a terminal it pages them (:n, :p between
     * pages), else it prints them laid out */
    char **av = malloc((nfound + 4) * sizeof *av), width[16];
    int n = 0;
    if (!av) { perror("man"); return 1; }
    av[n++] = "mdv";
    if (!isatty(1)) {
        char *w = getenv("MANWIDTH");
        snprintf(width, sizeof width, "%d", w && atoi(w) > 0 ? atoi(w) : 80);
        av[n++] = "-w";
        av[n++] = width;
    }
    for (int k = 0; k < nfound; k++) av[n++] = found[k];
    av[n] = 0;
    fflush(stdout);
    execvp("mdv", av);
    execv("/bin/mdv", av);
    perror("man: mdv");
    return 1;
}
