#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

static char buf[64 * 1024];

int main(void)
{
    int child = fork();
    if (child < 0) return 1;
    if (!child) {
        char input[8];
        if (read(0, input, sizeof(input)) <= 0) _exit(1);
        static const char peer[] = "PEER ran during SD write\n";
        if (write(1, peer, sizeof(peer) - 1) != sizeof(peer) - 1) _exit(1);
        _exit(0);
    }
    int fd = open("/tmp/sdwrite", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return 1;
    buf[0] = 'S'; buf[1] = 'D'; buf[2] = 'I'; buf[3] = 'O';
    if (write(fd, buf, sizeof(buf)) != sizeof(buf) || close(fd) < 0) return 1;
    int status;
    return waitpid(child, &status, 0) != child || status != 0;
}
