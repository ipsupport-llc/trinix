#include <errno.h>
#include <stdio.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

static int check(int ok, const char *what)
{
    if (!ok) fprintf(stderr, "clocktest: %s (errno %d)\n", what, errno);
    return !ok;
}

int main(void)
{
    struct timespec before, after, rt;
    struct timeval tv = { 100, 500000 }, now;
    long start = uptime();
    time_t epoch = time(0);
    int failed = 0, status;
    failed |= check(epoch > 1577836800, "emulator clock initialized from the host");
    failed |= check(clock_gettime(CLOCK_MONOTONIC, &before) == 0, "monotonic before");
    failed |= check(settimeofday(&tv, 0) == 0, "root settimeofday");
    failed |= check(gettimeofday(&now, 0) == 0 && now.tv_sec >= 100 &&
                    now.tv_sec <= 100 + (uptime() - start + 500) / 1000 &&
                    (now.tv_sec > 100 || now.tv_usec >= 500000), "coherent fractional realtime");
    rt.tv_sec = -86400;
    rt.tv_nsec = 0;
    failed |= check(clock_settime(CLOCK_REALTIME, &rt) == 0 &&
                    time(0) >= -86400 && time(0) < -86000,
                    "pre-epoch CLOCK_REALTIME step");
    failed |= check(clock_gettime(CLOCK_MONOTONIC, &after) == 0 &&
                    after.tv_sec >= before.tv_sec &&
                    (after.tv_sec > before.tv_sec || after.tv_nsec >= before.tv_nsec) &&
                    after.tv_sec * 1000 + after.tv_nsec / 1000000 <= uptime(),
                    "monotonic did not jump");
    rt.tv_nsec = 1000000000;
    failed |= check(clock_settime(CLOCK_REALTIME, &rt) == -1 && errno == EINVAL,
                    "invalid fraction rejected");
    rt.tv_nsec = 0;
    failed |= check(clock_settime(CLOCK_MONOTONIC, &rt) == -1 && errno == EINVAL,
                    "monotonic step rejected");
    failed |= check(clock_settime(CLOCK_REALTIME, 0) == -1 && errno == EFAULT,
                    "null timespec rejected");
    long pid = fork();
    if (pid == 0) {
        if (setuid(1000) < 0) _exit(1);
        _exit(!(clock_settime(CLOCK_REALTIME, &rt) == -1 && errno == EPERM &&
                settimeofday(&tv, 0) == -1 && errno == EPERM));
    }
    failed |= check(pid > 0 && waitpid(pid, &status, 0) == pid &&
                    WIFEXITED(status) && WEXITSTATUS(status) == 0, "unprivileged step rejected");
    rt.tv_sec = epoch;
    failed |= check(clock_settime(CLOCK_REALTIME, &rt) == 0, "restore emulator time");
    if (!failed) puts("CLOCK-OK");
    return failed;
}
