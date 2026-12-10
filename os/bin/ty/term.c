/* term.c - the terminal module: positional, statically typed calls. */
#include "ty.h"
char *term_names[] = { "start", "stop", "size", "key", "decode", "frame", "move", "clear",
    "style", "cursor", "alternate", "columns", "cut", "view", "paint", "inverse", "status", "line", "text", "history", "sethistory", "editor", "answer", "interrupts", "pasting", 0 };
Type *term_call(char *f, Node *n, Buf *o)
{
    Op ops[5];
    int nkw, na = countargs(n->b, &nkw), count = 0;
    Type *want[5], *ret = T_STR;
    char *fmt = 0;
    if (!strcmp(f, "start")) { fmt = "ty_term_start()"; ret = T_BOOL; }
    else if (!strcmp(f, "interrupts")) { fmt = "ty_interrupts()"; ret = T_NONE; }
    else if (!strcmp(f, "stop")) { fmt = "ty_term_stop()"; ret = T_NONE; }
    else if (!strcmp(f, "size")) { fmt = "ty_term_size()"; ret = mklist(T_INT); }
    else if (!strcmp(f, "key")) { count = 1; want[0] = T_INT; fmt = "ty_term_key(%0)"; }
    else if (!strcmp(f, "frame")) { count = 1; want[0] = T_STR; fmt = "ty_term_frame(%0)"; ret = T_NONE; }
    else if (!strcmp(f, "decode")) { count = 1; want[0] = T_STR; fmt = "ty_term_decode(%0)"; }
    else if (!strcmp(f, "move")) { count = 2; want[0] = want[1] = T_INT; fmt = "ty_term_move(%0, %1)"; }
    else if (!strcmp(f, "clear")) fmt = "\"\\033[2J\"";
    else if (!strcmp(f, "style")) { count = 3; want[0] = want[1] = T_INT; want[2] = T_BOOL; fmt = "ty_term_style(%0, %1, %2)"; }
    else if (!strcmp(f, "cursor")) { count = 1; want[0] = T_BOOL; fmt = "(%0 ? \"\\033[?25h\" : \"\\033[?25l\")"; }
    else if (!strcmp(f, "alternate")) { count = 1; want[0] = T_BOOL; fmt = "(%0 ? \"\\033[?1049h\" : \"\\033[?1049l\")"; }
    else if (!strcmp(f, "columns")) { count = 1; want[0] = T_STR; fmt = "ty_term_columns(%0)"; ret = T_INT; }
    else if (!strcmp(f, "cut")) { count = 3; want[0] = T_STR; want[1] = want[2] = T_INT; fmt = "ty_term_cut(%0, %1, %2)"; }
    else if (!strcmp(f, "view")) { count = 4; want[0] = T_STR; want[1] = want[2] = want[3] = T_INT; fmt = "ty_term_view(%0, %1, %2, %3)"; }
    else if (!strcmp(f, "paint")) { count = 5; want[0] = want[1] = mklist(T_STR); want[2] = want[3] = want[4] = T_INT; fmt = "ty_term_paint(%0, %1, %2, %3, %4)"; }
    else if (!strcmp(f, "inverse")) fmt = "\"\\033[0;7m\"";
    else if (!strcmp(f, "status")) { count = 2; want[0] = T_STR; want[1] = T_INT; fmt = "ty_term_status(%0, %1)"; }
    else if (!strcmp(f, "line")) { count = 1; want[0] = T_STR; fmt = "ty_term_line(%0)"; }
    else if (!strcmp(f, "text")) fmt = "ty_term_text()";
    else if (!strcmp(f, "pasting")) { fmt = "ty_term_pasting()"; ret = T_BOOL; }
    else if (!strcmp(f, "history")) { fmt = "ty_term_history()"; ret = mklist(T_STR); }
    else if (!strcmp(f, "sethistory")) { count = 1; want[0] = mklist(T_STR); fmt = "ty_term_sethistory(%0)"; ret = T_NONE; }
    else if (!strcmp(f, "editor")) { count = 1; want[0] = T_INT; fmt = "ty_term_editor(%0)"; }
    else if (!strcmp(f, "answer")) { count = 1; want[0] = T_STR; fmt = "ty_term_answer(%0)"; }
    if (!fmt) err(n->line, "unknown term function %s", f);
    if (nkw) err(n->line, "term.%s takes positional arguments", f);
    nargs(n, f, na, count, count);
    int i = 0;
    for (Node *a = n->b; a; a = a->next) { gop(&ops[i], a, 0); need(n, ops[i].t, want[i], f); i++; }
    callf(o, fmt, ops, count);
    return ret;
}
