# POSIX_SPAWN(3)

## NAME

posix_spawn, posix_spawnp, posix_spawn_file_actions_init, posix_spawn_file_actions_destroy, posix_spawn_file_actions_addopen, posix_spawn_file_actions_addclose, posix_spawn_file_actions_adddup2, posix_spawnattr_init, posix_spawnattr_destroy, posix_spawnattr_setflags, posix_spawnattr_getflags, posix_spawnattr_setpgroup, posix_spawnattr_getpgroup, posix_spawnattr_setsigmask, posix_spawnattr_getsigmask, posix_spawnattr_setsigdefault, posix_spawnattr_getsigdefault - start a program in a new process

## SYNOPSIS

    #include <spawn.h>

    int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa,
                    const posix_spawnattr_t *attr, char *const argv[], char *const envp[]);
    int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa,
                     const posix_spawnattr_t *attr, char *const argv[], char *const envp[]);

    int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa);
    int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa);
    int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *fa, int fd,
                                         const char *path, int oflag, mode_t mode);
    int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *fa, int fd);
    int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa, int fd, int newfd);

    int posix_spawnattr_init(posix_spawnattr_t *a);
    int posix_spawnattr_destroy(posix_spawnattr_t *a);
    int posix_spawnattr_setflags(posix_spawnattr_t *a, short flags);
    int posix_spawnattr_getflags(const posix_spawnattr_t *a, short *flags);
    int posix_spawnattr_setpgroup(posix_spawnattr_t *a, pid_t pgroup);
    int posix_spawnattr_getpgroup(const posix_spawnattr_t *a, pid_t *pgroup);
    int posix_spawnattr_setsigmask(posix_spawnattr_t *a, const sigset_t *mask);
    int posix_spawnattr_getsigmask(const posix_spawnattr_t *a, sigset_t *mask);
    int posix_spawnattr_setsigdefault(posix_spawnattr_t *a, const sigset_t *def);
    int posix_spawnattr_getsigdefault(const posix_spawnattr_t *a, sigset_t *def);

    POSIX_SPAWN_RESETIDS 1  POSIX_SPAWN_SETPGROUP 2  POSIX_SPAWN_SETSIGDEF 4
    POSIX_SPAWN_SETSIGMASK 8  POSIX_SPAWN_SETSCHEDPARAM 16  POSIX_SPAWN_SETSCHEDULER 32

## DESCRIPTION

**posix_spawn** starts the program *path* in a new process, a child of
the caller, with the arguments *argv* and the environment *envp* (the
caller's `environ` when *envp* is null), and stores the child's pid
in *pid* when *pid* is not null. **posix_spawnp** is the same, but a
*file* without a `/` is looked up in the directories of the caller's
PATH, as execvp does (`/bin:/usr/bin` when PATH is unset or empty).

The child is made with fork(2). Before it runs the program it does,
in this order:

1. what the attributes *attr* ask for, when *attr* is not null (see
   below);
2. the file actions of *fa*, when it is not null, in the order they
   were added;
3. execve(2) of the program.

If any of these fails, the child sends the error number to the parent
through a pipe that execve closes, and exits with status 127; the
parent reaps it and returns that error. So when posix_spawn returns 0,
the program is running; the child is the caller's to wait for
(waitpid(2)). Threads may call posix_spawn at the same time: each
makes its pipe and forks under one lock, so no other spawned program
keeps a pipe's write end open. A plain fork(2) by another thread in
that moment still can (there is no pipe2).

### File actions

A `posix_spawn_file_actions_t` is a list of actions, made empty by
**posix_spawn_file_actions_init** and freed by
**posix_spawn_file_actions_destroy**:

- **addopen**: open *path* with *oflag* and *mode* as open(2) does, and
  make the result descriptor *fd* (the path is copied);
- **addclose**: close *fd*; closing a descriptor that is not open is
  not an error;
- **adddup2**: make *newfd* a copy of *fd*, as dup2(2); when the two
  are equal, *fd* stays open and loses FD_CLOEXEC.

### Attributes

A `posix_spawnattr_t` is set up by **posix_spawnattr_init** (all zero:
no flags) and changed with the set functions; the get functions read
it back, and **posix_spawnattr_destroy** does nothing. The flags say
which of the other attributes are used:

- **POSIX_SPAWN_SETSIGDEF**: the signals of the *sigdefault* set get
  their default action (SIGKILL and SIGSTOP excepted);
- **POSIX_SPAWN_SETSIGMASK**: the child's signal mask becomes the
  *sigmask* set (sigprocmask(2));
- **POSIX_SPAWN_SETPGROUP**: the child goes into the process group
  *pgroup*, or into a new group of its own when *pgroup* is 0
  (setpgid(2));
- **POSIX_SPAWN_RESETIDS**: the child's effective user and group ids
  become its real ones;
- **POSIX_SPAWN_SETSCHEDPARAM**, **POSIX_SPAWN_SETSCHEDULER**: accepted;
  they do nothing.

Signals that the caller catches get their default action in the
program anyway, as after any execve; ignored ones stay ignored unless
SETSIGDEF names them.

## EXIT STATUS

Every function returns 0 on success and an error number on failure;
`errno` is not the way they report. posix_spawn and posix_spawnp
return the error of fork, pipe, a file action, an attribute or execve:

- **ENOENT**, **EACCES**, **ENOEXEC**, ...: what execve, or open in a
  file action, gave (posix_spawnp: EACCES when a file of that name was
  found but could not be run, else ENOENT);
- **EBADF**: a file action named a descriptor that is not open;
- **EAGAIN**, **ENOMEM**: fork or pipe failed.

The add functions return **EBADF** for a negative descriptor and
**ENOMEM** when memory runs out; posix_spawnattr_setflags returns
**EINVAL** for a flag outside the six.

## EXAMPLES

    posix_spawn_file_actions_t fa;
    char *argv[] = { "ls", "-l", 0 };
    pid_t pid;
    int st;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/tmp/out", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (posix_spawnp(&pid, "ls", &fa, 0, argv, 0) == 0) waitpid(pid, &st, 0);
    posix_spawn_file_actions_destroy(&fa);

## STANDARDS

POSIX.1, with these differences: the scheduling attributes
(POSIX_SPAWN_SETSCHEDPARAM, POSIX_SPAWN_SETSCHEDULER) are accepted
and have no effect, and there are no posix_spawnattr_setschedparam or
setschedpolicy functions; there is no POSIX_SPAWN_SETSID, and no
addchdir or addfchdir file actions. The attributes are applied before the file actions, and RESETIDS after
the process group and the mask. It is fork and execve underneath, not
a vfork.

## SEE ALSO

fork(2), execve(2), waitpid(2), setpgid(2), sigprocmask(2), sigaction(2), open(2), dup(2)
