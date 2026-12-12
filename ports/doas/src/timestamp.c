/* timestamp.c - doas persist timestamps for trinix, after OpenDoas 6.8.2.
 * OpenDoas keeps the realtime timeout in the file's mtime and the boot-time
 * timeout in its atime. TFS has one file time, so both expiry times are in
 * the file itself; the file stays unreadable in a root-only directory. */
#include "config.h"

#include <sys/types.h>
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "doas.h"

#define TIMESTAMP_DIR "/run/doas"

static char path[128];

static int
parent_identity(pid_t ppid, long *sid, long *tty, long *start)
{
	char file[64], buf[512], *p, *q;
	int fd, field;
	long n;

	snprintf(file, sizeof file, "/proc/%ld/stat", (long)ppid);
	fd = open(file, O_RDONLY);
	if (fd == -1)
		return -1;
	n = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (n <= 0)
		return -1;
	buf[n] = 0;
	q = strrchr(buf, ')');
	if (!q)
		return -1;
	p = q + 2;
	*sid = *tty = *start = -1;
	for (field = 3; field <= 22; field++) {
		char *end;
		long v;
		while (*p == ' ')
			p++;
		if (!*p)
			return -1;
		if (field == 3) {
			v = 0;
			end = p;
			while (*end && *end != ' ')
				end++;
		} else {
			v = strtol(p, &end, 10);
		}
		if (field == 6)
			*sid = v;
		else if (field == 7)
			*tty = v;
		else if (field == 22) {
			*start = v;
			return 0;
		}
		p = end;
		while (*p && *p != ' ')
			p++;
	}
	return -1;
}

static int
timestamp_path(void)
{
	pid_t ppid = getppid();
	long sid, tty, start;

	if (parent_identity(ppid, &sid, &tty, &start) == -1)
		return -1;
	if (sid != getsid(ppid))
		return -1;
	snprintf(path, sizeof path, "%s/%ld-%ld-%ld-%ld-%ld", TIMESTAMP_DIR,
	    (long)ppid, sid, tty, start, (long)getuid());
	return 0;
}

static int
read_expiries(int fd, long *bootexp, long *realexp)
{
	char buf[80], *p, *end;
	long n;

	if (lseek(fd, 0, SEEK_SET) == -1)
		return -1;
	n = read(fd, buf, sizeof buf - 1);
	if (n <= 0)
		return -1;
	buf[n] = 0;
	p = buf;
	*bootexp = strtol(p, &end, 10);
	if (end == p || *end != '\n')
		return -1;
	p = end + 1;
	*realexp = strtol(p, &end, 10);
	if (end == p)
		return -1;
	return 0;
}

int
timestamp_open(int *valid, int timeout)
{
	struct stat sb;
	struct timespec boot, real;
	long bootexp, realexp, fd;

	*valid = 0;
	if (timestamp_path() == -1)
		return -1;
	fd = open(path, O_RDWR | O_NOFOLLOW);
	if (fd == -1) {
		char temp[160];
		if (errno != ENOENT)
			return -1;
		if (mkdir("/run", 0755) == -1 && errno != EEXIST)   /* disks made before /run */
			return -1;
		if (mkdir(TIMESTAMP_DIR, 0700) == -1 && errno != EEXIST)
			return -1;
		if (stat(TIMESTAMP_DIR, &sb) == -1 || !S_ISDIR(sb.st_mode) ||
		    sb.st_uid != 0 || (sb.st_mode & 0777) != 0700)
			return -1;
		snprintf(temp, sizeof temp, "%s/.%ld", TIMESTAMP_DIR, (long)getpid());
		unlink(temp);
		fd = open(temp, O_RDWR | O_CREAT | O_EXCL, 0600);
		if (fd == -1)
			return -1;
		/* the kernel takes a mode of 0 as "none given" (0666), so
		 * clear it here; root still reads and writes the file */
		if (fchmod(fd, 0) == -1 || chown(temp, 0, getgid()) == -1 ||
		    rename(temp, path) == -1) {
			close(fd);
			unlink(temp);
			return -1;
		}
	}
	if (fstat(fd, &sb) == -1 || !S_ISREG(sb.st_mode) || sb.st_uid != 0 ||
	    sb.st_gid != getgid() || (sb.st_mode & 0777) != 0) {
		close(fd);
		return -1;
	}
	if (clock_gettime(CLOCK_BOOTTIME, &boot) == -1 ||
	    clock_gettime(CLOCK_REALTIME, &real) == -1)
		return fd;
	/* valid while both expiry times are ahead, and neither is further
	 * ahead than a fresh timestamp would be (a clock set back) */
	if (read_expiries(fd, &bootexp, &realexp) == 0 &&
	    bootexp > boot.tv_sec && realexp > real.tv_sec &&
	    bootexp <= boot.tv_sec + timeout + 1 &&
	    realexp <= real.tv_sec + timeout + 1)
		*valid = 1;
	return fd;
}

int
timestamp_set(int fd, int timeout)
{
	struct timespec boot, real;
	char buf[80];
	int n;

	if (clock_gettime(CLOCK_BOOTTIME, &boot) == -1 ||
	    clock_gettime(CLOCK_REALTIME, &real) == -1)
		return -1;
	n = snprintf(buf, sizeof buf, "%022ld\n%022ld\n", boot.tv_sec + timeout,
	    real.tv_sec + timeout);
	lseek(fd, 0, SEEK_SET);
	if (write(fd, buf, n) != n)
		return -1;
	return 0;
}

int
timestamp_clear(void)
{
	if (timestamp_path() == -1)
		return -1;
	return unlink(path);
}
