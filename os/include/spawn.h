#ifndef _SPAWN_H
#define _SPAWN_H
/* <spawn.h> - posix_spawn over fork and execve (os/lib/spawn.c).
 * The child applies the attributes (signals set to default, signal
 * mask, process group, POSIX_SPAWN_RESETIDS), then the file actions
 * in their order, then runs the program; an error on the way comes
 * back to the parent through a close-on-exec pipe as the result, and
 * the child is reaped. posix_spawnp looks the file up in PATH as
 * execvp does, but with the envp given. The scheduling attributes are
 * accepted and have no effect. */
#include <sys/types.h>
#include <signal.h>
#define POSIX_SPAWN_RESETIDS      1
#define POSIX_SPAWN_SETPGROUP     2
#define POSIX_SPAWN_SETSIGDEF     4
#define POSIX_SPAWN_SETSIGMASK    8
#define POSIX_SPAWN_SETSCHEDPARAM 16
#define POSIX_SPAWN_SETSCHEDULER  32
struct __spawn_action;
typedef struct { int n, cap; struct __spawn_action *a; } posix_spawn_file_actions_t;
typedef struct { short flags; pid_t pgroup; sigset_t mask, def; } posix_spawnattr_t;
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa,
                const posix_spawnattr_t *attr, char *const argv[], char *const envp[]);
int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa,
                 const posix_spawnattr_t *attr, char *const argv[], char *const envp[]);
int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa);
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa);
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *fa, int fd, const char *path, int oflag, mode_t mode);
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *fa, int fd);
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa, int fd, int newfd);
int posix_spawnattr_init(posix_spawnattr_t *a);
int posix_spawnattr_destroy(posix_spawnattr_t *a);
int posix_spawnattr_getflags(const posix_spawnattr_t *a, short *flags);
int posix_spawnattr_setflags(posix_spawnattr_t *a, short flags);
int posix_spawnattr_getpgroup(const posix_spawnattr_t *a, pid_t *pgroup);
int posix_spawnattr_setpgroup(posix_spawnattr_t *a, pid_t pgroup);
int posix_spawnattr_getsigmask(const posix_spawnattr_t *a, sigset_t *mask);
int posix_spawnattr_setsigmask(posix_spawnattr_t *a, const sigset_t *mask);
int posix_spawnattr_getsigdefault(const posix_spawnattr_t *a, sigset_t *def);
int posix_spawnattr_setsigdefault(posix_spawnattr_t *a, const sigset_t *def);
#endif
