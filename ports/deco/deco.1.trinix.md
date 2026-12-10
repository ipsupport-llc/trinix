## STANDARDS

deco is not in POSIX. trinix's deco keeps its menu, profile and help
in /usr/share/deco (upstream: /usr/lib/deco) and behaves more like
Midnight Commander than the page says: the Columns view sorted by
name is the default, the panels take the whole screen and follow its
size, F3 on a `.md` file opens it with mdv(1) and on a binary file the
hex view (a tryte is three base-27 digits there), the panels live on
the alternate screen (^O shows the commands' output), ^S searches in
the panel, Esc Enter puts the file name into the command line. Text is
Unicode, not KOI8: ^N and ^O do not switch to Cyrillic input.

This page is deco's own deco.1 by Serge Vakulenko, converted to
Markdown by man/troff2md.py; it is under deco's MIT license
(ports/deco/LICENSE.txt).
