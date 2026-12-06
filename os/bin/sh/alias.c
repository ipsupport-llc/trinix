/* alias.c - alias and unalias.
 *
 *   alias                 lists every alias as  alias name='value'
 *   alias name            shows one
 *   alias name=value ...  defines
 *   unalias name ... | -a removes
 *
 * A simple command whose first word (after assignments) is an alias
 * name, written without quotes or expansions, runs as the alias's text
 * followed by the command's other words, as written; its redirections
 * and assignments apply around it. An alias is not expanded again
 * inside its own text, so `alias ls='ls -F'` works.
 */
#include "sh.h"

#define NALIAS 64

static struct { char *name, *value; int busy; } al[NALIAS];

static int find(char *name)
{
    for (int i = 0; i < NALIAS; i++) if (al[i].name && !strcmp(al[i].name, name)) return i;
    return -1;
}

static void show(int i)
{
    printf("alias %s='", al[i].name);
    for (char *p = al[i].value; *p; p++) {
        if (*p == '\'') printf("'\\''");
        else putchar(*p);
    }
    printf("'\n");
}

/* command -v: an alias as alias(1) shows it; 0 when there is none */
int alias_show(char *name)
{
    int i = find(name);
    if (i < 0) return 0;
    show(i);
    return 1;
}

int b_alias(int argc, char **argv)
{
    int st = 0;
    if (argc == 1) {
        for (int i = 0; i < NALIAS; i++) if (al[i].name) show(i);
        return 0;
    }
    for (int k = 1; k < argc; k++) {
        char *eq = strchr(argv[k], '=');
        if (!eq) {
            int i = find(argv[k]);
            if (i < 0) { sh_error("alias: %s: not found", argv[k], 0); st = 1; }
            else show(i);
            continue;
        }
        *eq = 0;
        int i = find(argv[k]);
        if (i < 0) for (i = 0; i < NALIAS && al[i].name; i++) ;
        if (i == NALIAS) { sh_error("alias: too many aliases", 0, 0); *eq = '='; return 1; }
        if (!al[i].name) al[i].name = strdup(argv[k]);
        free(al[i].value);
        al[i].value = strdup(eq + 1);
        *eq = '=';
    }
    return st;
}

int b_unalias(int argc, char **argv)
{
    int st = 0;
    if (argc == 2 && !strcmp(argv[1], "-a")) {
        for (int i = 0; i < NALIAS; i++) { free(al[i].name); free(al[i].value); al[i].name = al[i].value = 0; }
        return 0;
    }
    for (int k = 1; k < argc; k++) {
        int i = find(argv[k]);
        if (i < 0) { sh_error("unalias: %s: not found", argv[k], 0); st = 1; continue; }
        free(al[i].name);
        free(al[i].value);
        al[i].name = al[i].value = 0;
    }
    return st;
}

/* the alias's text and the other words, for run_string; 0 when word
 * (as written) is not an alias to expand here. *slot marks it busy. */
char *alias_text(char **words, int nwords, int *slot)
{
    if (nwords < 1) return 0;
    for (char *p = words[0]; *p; p++)
        if (*p == '\'' || *p == '"' || *p == '\\' || *p == '$' || *p == '`') return 0;
    int i = find(words[0]);
    if (i < 0 || al[i].busy) return 0;
    long n = strlen(al[i].value) + 2;
    for (int k = 1; k < nwords; k++) n += strlen(words[k]) + 1;
    char *s = malloc(n);
    if (!s) return 0;
    strcpy(s, al[i].value);
    for (int k = 1; k < nwords; k++) { strcat(s, " "); strcat(s, words[k]); }
    al[i].busy = 1;
    *slot = i;
    return s;
}

void alias_done(int slot) { al[slot].busy = 0; }
