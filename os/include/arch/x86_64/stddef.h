/* stddef.h for x86-64 (docs/ARCH.md step C2): LP64 */
typedef unsigned long size_t;
typedef long ptrdiff_t;
#define offsetof(type, m) ((unsigned long)&((type *)0)->m)
