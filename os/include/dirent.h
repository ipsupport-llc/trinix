#ifndef _DIRENT_H
#define _DIRENT_H
struct dirent { long d_ino; char d_name[256]; };   /* an entry as on the disk: NAME_MAX 255 and NUL */
typedef struct { int fd; struct dirent ent; } DIR;
DIR *opendir(char *path);
DIR *fdopendir(int fd);
int dirfd(DIR *d);
void rewinddir(DIR *d);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);
#endif
