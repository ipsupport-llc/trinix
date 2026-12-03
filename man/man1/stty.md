# STTY(1)

## NAME

stty - show or change the terminal's settings

## SYNOPSIS

    stty
    stty -a
    stty -g
    stty OPERAND...

## DESCRIPTION

**stty** works on the terminal that is its standard input (tty(4)).
Without operands it shows the settings that differ from those a
terminal starts with (`stty sane`); with **-a** it shows all of them:
the speed and the window size, the control characters, `min` and
`time`, and the flags of the four mode words (control, input, output,
local), a flag that is off with a `-` before it. **-g** prints all the
settings as one operand, numbers in hexadecimal separated by colons,
that given back to stty sets them again.

The operands are applied from left to right, and the terminal is set
once at the end (after its output is written). They are:

- **A flag**, to turn it on, or with `-` before it to turn it off:
  - control: `parenb`, `parodd`, `cs5`, `cs6`, `cs7`, `cs8` (the
    character size: these four cannot take `-`), `hupcl` (also `hup`),
    `cstopb`, `cread`, `clocal`;
  - input: `ignbrk`, `brkint`, `ignpar`, `parmrk`, `inpck`, `istrip`,
    `inlcr`, `igncr`, `icrnl`, `ixon`, `ixoff`, `ixany`, `imaxbel`,
    `iutf8`;
  - output: `opost`, `olcuc`, `onlcr`, `ocrnl`, `onocr`, `onlret`,
    `ofill`, `ofdel`, `tab0`, `tab3` (no `-`);
  - local: `isig`, `icanon`, `iexten`, `echo`, `echoe`, `echok`,
    `echonl`, `noflsh`, `tostop`, `echoctl`, `echoprt`, `echoke`.
- **A control character** and its value: `intr`, `quit`, `erase`,
  `kill`, `eof`, `eol`, `eol2`, `start`, `stop`, `susp`, `rprnt`,
  `werase`, `lnext`, `discard`. The value is a character, `^X` for a
  control character, `^?` for DEL, or `^-` or `undef` to turn it off.
- **min N**, **time N**: the VMIN and VTIME of raw mode.
- **N**, **ispeed N**, **ospeed N**: a speed in baud, one of 0, 50, 75,
  110, 134, 150, 200, 300, 600, 1200, 1800, 2400, 4800, 9600, 19200,
  38400.
- **rows N**, **cols N** (or **columns N**): the window size, which
  sends SIGWINCH to the foreground process group; **size** prints the
  rows and the columns.
- **A combination**:
  - `sane`: the settings a terminal starts with (the speed kept): icrnl,
    opost onlcr, cs8, isig icanon echo echoe echok iexten, and the
    characters ^C ^\\ ^? ^U ^D ^Q ^S ^Z ^W, min 1, time 0;
  - `raw`: no input processing, no output processing, no signals and
    no line editing (`-icanon -isig -iexten -opost`, the input flags
    off), min 1 and time 0; `-raw` or `cooked`: `brkint icrnl opost
    isig icanon iexten`;
  - `nl`: `-icrnl`; `-nl`: `icrnl -inlcr -igncr`;
  - `ek`: erase ^? and kill ^U;
  - `evenp` or `parity`: `parenb -parodd cs7`; `oddp`: `parenb parodd
    cs7`; `-evenp`, `-oddp`, `-parity`: `-parenb cs8`.
- **The output of stty -g**: every setting at once (hexadecimal
  numbers separated by `:`; one that is negative is refused).

Which of these the line discipline acts on is told in tty(4): ICANON,
ECHO, ISIG with VINTR, VQUIT and VSUSP, ICRNL, OPOST, ONLCR, TOSTOP,
the editing characters, VMIN and VTIME. The others are kept and shown,
and change nothing.

## OPTIONS

- **-a**: show all the settings.
- **-g**: show all the settings in the form stty reads back.

## EXIT STATUS

0; 1 when standard input is not a terminal, an operand is unknown or
lacks its value, or the terminal could not be set.

## EXAMPLES

    stty -a
    saved=$(stty -g); stty -echo; read pw; stty "$saved"
    stty intr ^X
    stty tostop              # a background job stops when it writes
    stty sane

## STANDARDS

POSIX stty. Setting the speed has no effect (trinix's terminals have
no line speed), and the shown speed is what was last set. **-a** and
**-g** take no operands. The flags POSIX leaves to the system beyond
its own are Linux's (`iutf8`, `echoctl`, `echoke` and the like).

## SEE ALSO

tty(4), console(4), pty(4), sh(1), tty(1)
