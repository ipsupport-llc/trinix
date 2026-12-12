## TRINIX

Install with `pkg install file`. The magic database is the text file
/pkg/share/misc/magic, which the package carries; $MAGIC names another.
No compiled .mgc is used or built. `-C` is therefore not useful in this
build. Compression inspection helpers (`-z` and `-Z`),
seccomp, Landlock, xlocale and threads are not included.

On trivm the inspected file is read as bytes: a raw file holding one
byte in a tryte stays those bytes; any other file goes through the byte
view described in tbytes(3), so text reads as the UTF-8 a binary machine
would have. Magic offsets and sizes count those bytes. A native text
file written only in the code points 0 through 255 is indistinguishable
from a raw byte file. Numeric magic types without `le` or `be` are
little-endian on trivm, which has no native byte order.

## STANDARDS

From file 5.48, under the BSD-2-Clause-style license in COPYING. file
is an extension to POSIX.
