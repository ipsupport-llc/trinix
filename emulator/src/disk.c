/* disk.c - the disk image of both machines: opened, flushed, closed.
 * A flush puts what the emulator wrote to the image on the host's disk
 * (host_fsync: fsync, F_FULLFSYNC on macOS, FlushFileBuffers on
 * Windows). The guest asks for one with the disk's command 0
 * (docs/ISA.md "Device and control registers", docs/ISA-RV64.md); the
 * emulator makes one itself when the guest powers off or reboots
 * ("halt", disk_close) and when it exits with an image open ("exit":
 * Ctrl-], a fatal error). A flush with no write since the last one that
 * worked has nothing to do and asks nothing of the host, so a guest
 * that flushes in a loop costs no host flushes. One that fails at halt
 * or exit is reported on stderr: the guest cannot hear of it any more.
 *
 * With $TRIVM_FLUSH_LOG naming a file (opened once, with the image),
 * every flush that worked appends a line to it: "guest", "halt" or
 * "exit", followed by " clean" when there was nothing to write (the
 * tests read it). */
#include "host.h"
#include "disk.h"
#include <stdlib.h>
#include <string.h>

static FILE *open_img;                  /* for the flush at exit */
static int dirty = 1;                   /* written since the last flush (at first: by whoever made the file) */
static FILE *flush_log;

static void flush_at_exit(void)
{
    if (open_img) disk_flush(open_img, "exit");
}

FILE *disk_open(const char *path)
{
    static int registered;
    FILE *f = fopen(path, "r+b");
    if (!f) return NULL;
    if (!registered) {
        const char *log = getenv("TRIVM_FLUSH_LOG");
        if (log && *log && (flush_log = fopen(log, "a"))) setvbuf(flush_log, NULL, _IONBF, 0);
        atexit(flush_at_exit);
        registered = 1;
    }
    open_img = f;
    dirty = 1;
    return f;
}

void disk_written(void) { dirty = 1; }

int disk_flush(FILE *f, const char *why)
{
    if (!f) return -1;
    int clean = !dirty;
    if (!clean && !host_fsync(f)) {
        if (strcmp(why, "guest")) fprintf(stderr, "trivm: the disk image's flush (%s) failed\n", why);
        return -2;
    }
    dirty = 0;
    if (flush_log) fprintf(flush_log, "%s%s\n", why, clean ? " clean" : "");
    return 0;
}

void disk_close(FILE *f)
{
    if (!f) return;
    disk_flush(f, "halt");
    if (f == open_img) open_img = NULL;
    fclose(f);
}
