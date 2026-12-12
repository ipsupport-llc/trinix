/* crlf.c - a source with CRLF line ends (decNumber has them): a
 * backslash before CR LF splices lines as before LF. */
#include "t.h"
#define SUM3(a, b, c) ((a) +   \
                       (b) +   \
                       (c))
#define FLAGS (0x1 | \
               0x4)
int main(void)
{
    show("sum3", SUM3(1, 2, 3));
    show("flags", FLAGS);
    show("line", __LINE__);
    return 0;
}
