# CHVT(8)

## NAME

chvt - show another screen terminal

## SYNOPSIS

    chvt N

## DESCRIPTION

**chvt** shows the screen's terminal N: 1 is /dev/ttyv0, up to 4, as
Alt+F1 to Alt+F4 on the keyboard do (vt(4)). Root only.

## EXIT STATUS

0 when it is shown; 1 without a screen or for a terminal there is not;
2 for a bad argument.

## SEE ALSO

vt(4), vtfont(8)
