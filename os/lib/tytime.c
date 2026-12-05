/* tytime.c - Tryton's time module (os/include/tryton.h,
 * docs/TRYTON-LIB.md): whole seconds in v1 (there are no floats).
 * time() is the epoch clock, monotonic() the clock that never goes
 * back (uptime's origin), sleep() a nanosleep that a pending Ctrl-C
 * under term.interrupts() turns into KeyboardInterrupt, as input()
 * does; another caught signal ends the wait early and it resumes. */
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <tryton.h>

long ty_time(void) { return (long)time(0); }

long ty_monotonic(void) { return uptime() / 1000; }

void ty_sleep(long seconds)
{
    if (seconds < 0) ty_fail("ValueError", "sleep length must be non-negative");
    struct timespec req = { seconds, 0 }, rem;
    while (nanosleep(&req, &rem) < 0) {
        if (errno != EINTR) ty_raise(ty_oserror(errno, 0));
        ty_check_interrupt();
        req = rem;
    }
    ty_check_interrupt();
}
