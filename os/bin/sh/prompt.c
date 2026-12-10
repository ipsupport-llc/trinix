/* Expand interactive shell prompts. */
#include <limits.h>
#include "sh.h"
#include <pwd.h>
#include <time.h>
#include <sys/utsname.h>

static void cat(char *d, long cap, char *s)
{
    long n = (long)strlen(d);
    while (*s && n < cap - 1) d[n++] = *s++;
    d[n] = 0;
}

/* bash-style escapes: \u \h \H \w \W \$ \n \t \d \s \v \e \[ \] \\ \! */
static void ps1_expand(char *ps, char *out, long cap)
{
    char t[300];
    out[0] = 0;
    for (; *ps; ps++) {
        if (*ps != '\\' || !ps[1]) { t[0] = *ps; t[1] = 0; cat(out, cap, t); continue; }
        ps++;
        t[0] = 0;
        switch (*ps) {
        case 'u': {
            struct passwd *pw = getpwuid(geteuid());
            cat(out, cap, pw ? pw->pw_name : "?");
            break;
        }
        case 'h': case 'H':
            if (gethostname(t, sizeof t) != 0) strcpy(t, "trinix");
            if (*ps == 'h' && strchr(t, '.')) *strchr(t, '.') = 0;
            cat(out, cap, t);
            break;
        case 'w': case 'W': {
            char cwd[PATH_MAX], *home = get_var("HOME");
            if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "?");
            long hl = home ? (long)strlen(home) : 0;
            if (hl > 1 && !strncmp(cwd, home, hl) && (cwd[hl] == 0 || cwd[hl] == '/')) {
                t[0] = '~';
                strcpy(t + 1, cwd + hl);
            } else strcpy(t, cwd);
            if (*ps == 'W' && strcmp(t, "/") && strrchr(t, '/')) cat(out, cap, strrchr(t, '/') + 1);
            else cat(out, cap, t);
            break;
        }
        case '$': cat(out, cap, geteuid() == 0 ? "#" : "$"); break;
        case 'n': cat(out, cap, "\n"); break;
        case 't': case 'd': {
            time_t now = time(0);
            strftime(t, sizeof t, *ps == 't' ? "%H:%M:%S" : "%a %b %d", localtime(&now));
            cat(out, cap, t);
            break;
        }
        case 's': cat(out, cap, "sh"); break;
        case 'v': { struct utsname u; uname(&u); cat(out, cap, u.release); break; }
        case 'e': cat(out, cap, "\033"); break;
        case '!': snprintf(t, sizeof t, "%d", edit_history_number()); cat(out, cap, t); break;
        case '[': case ']': break;
        case '\\': cat(out, cap, "\\"); break;
        default: t[0] = '\\'; t[1] = *ps; t[2] = 0; cat(out, cap, t);
        }
    }
}

/* the prompt for a new command (more = 0) or a continuation line */
void make_prompt(int more, char *out, long cap)
{
    char *ps = get_var(more ? "PS2" : "PS1");
    if (ps) { ps1_expand(ps, out, cap); return; }
    if (more) { strcpy(out, "> "); return; }
    ps1_expand("\\w\\$ ", out, cap);
}
