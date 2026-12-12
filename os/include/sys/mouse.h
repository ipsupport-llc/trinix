/* sys/mouse.h - /dev/mouse (mouse(4)): what the mice report, for
 * moused(8), and the screen ioctls it acts through. Shared by the
 * kernel (mouse.c, vt.c) and userland.
 *
 * A read gives whole records, oldest first. When the queue is full,
 * motion with the same buttons held merges into the last record; the
 * records carry the buttons held, so a slow reader loses motion's
 * detail, never a button's state.
 *
 * The acting ioctls name the terminal they mean (vt, from MOUSE_STATE):
 * when another one is shown by then (Alt-F2, chvt) they fail with
 * EAGAIN, and the daemon asks again. Only root outside a jail may use
 * them: MOUSE_INPUT types into a terminal. */
#ifndef _SYS_MOUSE_H
#define _SYS_MOUSE_H

struct mouse_event {
    long buttons;               /* held now: 1 left, 2 right, 4 middle */
    long dx, dy;                /* motion in the device's counts, right and down positive */
    long wheel;                 /* notches, away from the user positive */
    long flags;                 /* MOUSE_ABS: x, y place the pointer in 0..xmax, 0..ymax */
    long x, y, xmax, ymax;
};
#define MOUSE_ABS 1

/* the shown terminal: its size, and what its program asked for */
struct mouse_state {
    long vt, cols, rows;
    long mode;                  /* mouse reports: 0 none, 1000 presses, 1002 drags too, 1003 all motion */
    long sgr;                   /* reports in the SGR form (1006) */
    long alt;                   /* the alternate screen (a full-screen program) */
    long app_cursor;            /* cursor keys in application mode (ESC O A) */
    long bracketed;             /* bracketed paste (2004) */
};

struct mouse_cells { long vt, x0, y0, x1, y1; };
struct mouse_text { long vt, x0, y0, x1, y1, buf, len; };
struct mouse_input { long vt, buf, len, paste; };
struct mouse_report { long vt, button, press, x, y; };

#define MOUSE_STATE   0x4d01    /* struct mouse_state into *arg; ENXIO without a screen */
#define MOUSE_POINTER 0x4d02    /* struct mouse_cells: the pointer at cell (x0, y0); x0 < 0 hides it */
#define MOUSE_SELECT  0x4d03    /* struct mouse_cells: (x0, y0)..(x1, y1) in reading order highlighted; x0 < 0 clears */
#define MOUSE_TEXT    0x4d04    /* struct mouse_text: those cells' text into buf (UTF-8, a newline between rows,
                                 * no blanks at a row's end): its length, at most len */
#define MOUSE_INPUT   0x4d05    /* struct mouse_input: len bytes typed in; paste: newlines go as CR, and in
                                 * ESC [200~ .. ESC [201~ when the program asked for bracketed paste */
#define MOUSE_REPORT  0x4d06    /* struct mouse_report: an xterm report (button 0 left, 1 middle, 2 right,
                                 * 3 release, +32 motion, 64/65 the wheel) at cell x, y, in the form the
                                 * program asked for; ENOENT when it asks for none now */

#endif
