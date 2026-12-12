# EXECVE(2)

## NAME

execve, execv, execvp - run a program in place of the calling one

## SYNOPSIS

    #include <unistd.h>

    int execve(char *path, char **argv, char **envp);
    int execv(char *path, char **argv);
    int execvp(char *file, char **argv);
    extern char **environ;

## DESCRIPTION

**execve** replaces the program of the calling process with the one in
the file *path*. *argv* and *envp* are arrays of strings ending with a
null pointer; the new program starts with argc, argv and envp on its
stack. If *argv* is null or empty, the program gets *path* as its only
argument. The strings take at most `ARG_MAX` characters in all
(262144 bytes on riscv64 and x86-64, 177147 trytes on trivm), in at
most `ARG_MAX`/16 arguments and 1024 environment strings; more is E2BIG.

The file must be a regular file with an execute bit the caller may
use; root needs some x bit too. On trivm it is a TRX executable, on
riscv64 an ELF file. A file that starts with `#!` is a script: the
kernel runs the interpreter named on that line, with the optional
single argument after it, then the script's path, then the
original arguments after the first. Scripts may name scripts, three
levels deep.

What the new program keeps and loses:

- The pid, parent, process group, session, terminal, ids, umask,
  working directory, alarm, limits and open descriptors stay, except
  descriptors marked close-on-exec (`FD_CLOEXEC`, `O_CLOEXEC`), which
  are closed; closing them drops the process's record locks on their
  files.
- Signals with a handler go back to the default action; ignored ones
  stay ignored. The signal mask and the pending signals stay (POSIX),
  so a signal blocked and pending before execve is taken by the new
  program when it unblocks it.
- A file with the setuid bit (04000) sets the effective uid to the
  file's owner, setgid (02000) the effective gid to its group. The
  saved ids become the effective ones in every case.
- In a process with several threads, the kernel first checks that the
  file exists, then makes the other threads leave and waits for them;
  the caller goes on as the only thread. A failure after that point
  leaves the process with one thread.

**execv** passes `environ` as the environment. **execvp** looks for
*file* in the directories of `PATH` (`/bin:/usr/bin` when it is not
set) unless *file* holds a slash, and tries the next directory while
the error is ENOENT. These two are libc functions over **execve**.

## EXIT STATUS

On success there is no return: the new program runs. On failure -1
and `errno`, and the old program goes on.

### Errors

- **EFAULT**: *path*, *argv* or *envp* points outside the process.
- **ENOENT**, **ENOTDIR**, **ENAMETOOLONG**, **EACCES**: the path
  cannot be looked up.
- **EACCES**: not a regular file, or no execute permission.
- **ENOEXEC**: not an executable of this machine.
- **E2BIG**: too many arguments or environment strings, or too many
  trytes of them.
- **ELOOP**: `#!` interpreters nested more than three deep.
- **ENOMEM**: no memory for the new image.

## STANDARDS

POSIX.1. execl, execle, execlp and the rest of the family are libc
functions over these. The limits (256 arguments, 64 environment
strings) are smaller than most systems'. The `#!` line is split as
Linux does: one argument at most.

## SEE ALSO

fork(2), wait(2), _exit(2), sigaction(2), fcntl(2), sh(1)
