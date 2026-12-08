#ifndef SFTP_MISC_H
#define SFTP_MISC_H
#include <signal.h>

struct passwd;

struct passwd *pwcopy(struct passwd *);
int tilde_expand(const char *, uid_t, char **);
char *tilde_expand_filename(const char *, uid_t);
char *percent_expand(const char *, ...);
void sanitise_stdfd(void);
uint32_t get_u32(const void *);
void put_u32(void *, uint32_t);
char *ssh_get_progname(char *);
#define ssh_signal signal
#endif
