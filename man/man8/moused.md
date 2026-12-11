# MOUSED(8)

## NAME

moused - the mouse on the screen's terminals

## SYNOPSIS

    moused
    moused -d

## DESCRIPTION

**moused** reads the mice's records from mouse(4) and works the
screen's terminals (vt(4)) with them:

- The pointer moves a cell for every 8 by 16 counts of motion, and
  stops at the screen's edges; an absolute pointer (a tablet, QEMU's
  `usb-tablet`) places it.
- The left button selects: a click from its cell, a double click (within
  400 ms on the same cell) a word, a triple click the line; dragging
  extends the selection in the same unit. Releasing the button copies
  the selection. A word is a run of letters, digits and the like; a
  run of blanks or of the same punctuation selects as one.
- The middle or the right button pastes what was copied, newlines as
  Enter, and inside ESC [200~ .. ESC [201~ when the program asked for
  bracketed paste.
- The wheel in a full-screen program (the alternate screen) sends three
  Up or Down arrows a notch, in the program's cursor-key mode.
- A program that asked for mouse reports (xterm's modes 1000, 1002,
  1003, and SGR 1006: vim, less, the agent) gets those instead:
  presses, releases, drags or all motion as it asked, the wheel as
  buttons 64 and 65; nothing is selected then.

The kernel draws what moused tells it; when the terminal shown changes
(Alt-F2, chvt(8)) the selection goes and moused carries on with the new
one.

**-d** prints the records instead, one a line (`buttons 0 dx 3 dy -1
wheel 0`, `at X Y of XMAX YMAX` for an absolute pointer); stop the
service first, as only one reader may open the device.

## FILES

/etc/rc.d/moused: started at boot when `moused_enable` is YES, or AUTO
(the default) and a screen is attached; the service waits until it has
the device open (/var/run/moused.ready). A mouse moved before that is
not replayed.

## SEE ALSO

mouse(4), vt(4), chvt(8), rc.conf(5)
