/* bigfile - a file past the single indirect block (1.6M trytes): write
 * 5M trytes, read them back, cut the file in the middle of the double
 * indirect part, check; grow it again with truncate (a hole: zeros,
 * also in the rest of the block the cut left), write into the hole,
 * check; remove. Prints "bigfile ok". */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#define N 5000000L
#define CH 2187

static int val(long i) { return (int)(i * 7 % 9841) - 4920; }   /* trytes, negatives too */

int main(void)
{
    char buf[CH];
    char *path = "/tmp/bigfile";
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { perror(path); return 1; }
    for (long off = 0; off < N; off += CH) {
        long k = N - off < CH ? N - off : CH;
        for (long i = 0; i < k; i++) buf[i] = (char)val(off + i);
        if (write(fd, buf, k) != k) { perror("bigfile: write"); return 1; }
    }
    close(fd);
    struct stat st;
    if (stat(path, &st) < 0 || st.st_size != N) { printf("bigfile: size %ld\n", (long)st.st_size); return 1; }
    fd = open(path, O_RDONLY);
    for (long off = 0; off < N; off += CH) {
        long k = N - off < CH ? N - off : CH;
        if (read(fd, buf, k) != k) { printf("bigfile: short read at %ld\n", off); return 1; }
        for (long i = 0; i < k; i++)
            if (buf[i] != (char)val(off + i)) { printf("bigfile: wrong tryte at %ld\n", off + i); return 1; }
    }
    close(fd);
    long cut = 3000001;                       /* inside the double indirect blocks */
    if (truncate(path, cut) < 0 || stat(path, &st) < 0 || st.st_size != cut) { printf("bigfile: truncate\n"); return 1; }
    fd = open(path, O_RDONLY);
    lseek(fd, cut - 10, SEEK_SET);
    if (read(fd, buf, 20) != 10) { printf("bigfile: read past the cut\n"); return 1; }
    for (long i = 0; i < 10; i++) if (buf[i] != (char)val(cut - 10 + i)) { printf("bigfile: tail wrong\n"); return 1; }
    close(fd);
    long grown = cut + 100000;
    if (truncate(path, grown) < 0 || stat(path, &st) < 0 || st.st_size != grown) { printf("bigfile: grow\n"); return 1; }
    fd = open(path, O_RDWR);
    lseek(fd, cut, SEEK_SET);
    for (long off = cut; off < grown; off += CH) {
        long k = grown - off < CH ? grown - off : CH;
        if (read(fd, buf, k) != k) { printf("bigfile: short read in the hole at %ld\n", off); return 1; }
        for (long i = 0; i < k; i++) if (buf[i]) { printf("bigfile: not zero in the hole at %ld\n", off + i); return 1; }
    }
    long mid = cut + 50000;
    lseek(fd, mid, SEEK_SET);
    if (write(fd, "xyz", 3) != 3) { perror("bigfile: write into the hole"); return 1; }
    lseek(fd, mid - 5, SEEK_SET);
    if (read(fd, buf, 13) != 13 || buf[4] || buf[5] != 'x' || buf[7] != 'z' || buf[8]) { printf("bigfile: hole write\n"); return 1; }
    close(fd);
    if (stat(path, &st) < 0 || st.st_size != grown) { printf("bigfile: size after the hole write\n"); return 1; }
    if (unlink(path) < 0) { perror("bigfile: unlink"); return 1; }
    printf("bigfile ok\n");
    return 0;
}
