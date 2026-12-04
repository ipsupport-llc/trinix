# MODLOAD(2)

## NAME

modalloc, modload, modunload - load and unload kernel modules

## SYNOPSIS

    #include <trinix.h>

    struct modreq { long base, image, len, name, init, fini; };
    long modalloc(long trytes);
    int modload(struct modreq *r);
    int modunload(char *name);

## DESCRIPTION

A kernel module is an object file compiled against the kernel's
headers. It defines `long mod_init(void)`, which may refuse the load
by returning a negative error, and may define `long mod_exit(void)`,
which may refuse the unload the same way. The module is linked in user
space, as Linux 2.4 did it; these three calls are the kernel's part.
insmod(8) and rmmod(8) make them. All three are for root only.

**modalloc** reserves *trytes* units of kernel memory (whole pages)
for a module and returns the kernel address where it will run. The
caller links the module's object at that address against the running
kernel's symbols (/boot/kernel.map).

**modload** hands the linked image over. In *r*: `base` is the address
modalloc gave, `image` and `len` the image in the caller's memory,
`name` a pointer to the module's name (up to 15 chars), `init` and
`fini` the kernel addresses of mod_init and mod_exit (`fini` 0 when
there is none). The kernel copies the image to `base`, makes sure the
machine will fetch the new code, and calls mod_init. If mod_init
fails, the memory is freed and its error returned. Any failure of
modload frees the memory modalloc gave.

**modunload** calls the module's mod_exit, if it has one, and frees its
memory. If mod_exit returns an error, the module stays loaded.

Up to 16 modules can be loaded or reserved at a time. /proc/modules
lists the loaded ones (name, size, base), as lsmod(8) shows them.

## EXIT STATUS

modalloc returns the kernel address; modload and modunload return 0.
On failure -1 and `errno`.

### Errors

- **EPERM**: the caller's effective uid is not 0.
- **EINVAL**: (modalloc) *trytes* is 0 or less, or above 1000 pages;
  (modload) `base` was not given by modalloc, or `len`, `init` or
  `fini` lie outside the reserved memory.
- **ENOMEM**: (modalloc) no free frames, or all 16 module slots are in
  use.
- **EEXIST**: (modload) a module of that name is loaded.
- **ENOENT**: (modunload) no module of that name is loaded.
- **EFAULT**: an argument is outside the process.
- Any error mod_init or mod_exit returns, such as EBUSY.

## FILES

- `/lib/modules/NAME.o`: the modules.
- `/boot/kernel.map`: the running kernel's symbols, to link against.
- `/proc/modules`: what is loaded.

## STANDARDS

trinix's own. A module runs with the kernel's rights and the kernel
lock held; nothing checks what it does.

## SEE ALSO

insmod(8), rmmod(8), lsmod(8), sysctl(8)
