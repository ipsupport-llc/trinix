/* The test disk's init. Hold the pages until the host has measured them.
 * Have a child do the allocation so its page tables go away too. */
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>

int main(void)
{
    long size = 320 * 1024 * 1024;
    int fd = open("/dev/console", O_RDWR);
    if (fd < 0) return 1;
    int pid = fork();
    if (pid < 0) return 1;
    if (pid) {
        int status;
        if (wait(&status) != pid || status) return 1;
        write(fd, "pages released\n", 15);
        for (;;) pause();
    }
    char *p = sbrk(size);
    if (p == (void *)-1) return 1;
    for (long i = 0; i < size; i += 4096) p[i] = 85;
    write(fd, "pages filled\n", 13);
    char c;
    if (read(fd, &c, 1) != 1 || sbrk(-size) == (void *)-1) return 1;
    return 0;
}
