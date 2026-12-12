# MOUSE(4)

## NAME

mouse - the mice, for moused

## SYNOPSIS

    #include <sys/mouse.h>

    /dev/mouse       (major 14)

## DESCRIPTION

`/dev/mouse` gives the records of every mouse on the machine to one
reader, moused(8), which decides what the pointer and the buttons do.
The drivers are the kernel's: USB HID mice and tablets on boards and
QEMU's riscv64 machine (usbmouse.c), the PS/2 mouse on x86-64
(ps2kbd.c's second port, with the IntelliMouse wheel when the mouse
takes it). Only root outside a jail opens it, one process at a time
(EBUSY); while nobody has it open the records are dropped.

A read takes whole records, oldest first, and waits for one unless the
descriptor is non-blocking (EAGAIN); poll(2) reports POLLIN. A record:

    struct mouse_event {
        long buttons;               /* held now: 1 left, 2 right, 4 middle */
        long dx, dy;                /* motion, right and down positive */
        long wheel;                 /* notches, away from the user positive */
        long flags;                 /* MOUSE_ABS: x, y in 0..xmax, 0..ymax */
        long x, y, xmax, ymax;
    };

The records carry the buttons held, not their changes. When 64 wait
unread, motion merges into the last one while the buttons stay the same
and the oldest go after that: a slow reader loses detail, never a
button's state.

The screen's side, for the reader: ioctls on the same descriptor (root
outside a jail, whatever the node's mode). Each acting one names the
terminal (`vt`) it means and fails with EAGAIN when another is shown by
then.

`MOUSE_STATE` (struct mouse_state): the terminal shown, its size, and
what its program asked for: mouse reports (`mode` 1000, 1002 or 1003,
`sgr` for 1006), the alternate screen, cursor keys in application mode,
bracketed paste (2004). ENXIO without a screen.

`MOUSE_POINTER` (struct mouse_cells): the pointer at cell (x0, y0),
drawn with its colours swapped; x0 < 0 hides it. It is not drawn while
the program asks for mouse reports.

`MOUSE_SELECT` (struct mouse_cells): cells (x0, y0) to (x1, y1) in
reading order highlighted; x0 < 0 clears. A switch to another terminal
clears it too.

`MOUSE_TEXT` (struct mouse_text): the text of those cells into buf,
UTF-8, a newline between rows, no blanks at a row's end; returns its
length, at most len.

`MOUSE_INPUT` (struct mouse_input): len bytes (4096 at most) typed into
the terminal; with paste set, newlines go as CR and the whole is
wrapped in ESC [200~ .. ESC [201~ when the program asked for bracketed
paste.

`MOUSE_REPORT` (struct mouse_report): an xterm mouse report (button 0
left, 1 middle, 2 right, 3 release, +32 motion, 64 and 65 the wheel) at
a cell, in the form the program asked for; ENOENT when it asks for no
reports now.

When the reader closes the device the pointer and the highlight go.

## SEE ALSO

moused(8), vt(4), poll(2)
