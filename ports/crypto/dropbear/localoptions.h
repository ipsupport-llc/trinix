/* localoptions.h - trinix overrides of dropbear's default_options.h
 * (ports/dropbear/TRINIX.md). */

/* The server's privilege dropping (the whole connection running as the
 * user after authentication) is off: the connection would then open
 * and chown its pty as the user, and trinix's ptys are root's device
 * nodes (no devpts that gives the opener the slave). The session's
 * shell still runs as the user. sysoptions.h refuses stream forwarding
 * without it. */
#define DROPBEAR_SVR_DROP_PRIVS 0
#define DROPBEAR_SVR_LOCALSTREAMFWD 0
#define DROPBEAR_SVR_REMOTESTREAMFWD 0

/* The post-quantum hybrid key exchanges (sntrup761x25519-sha512,
 * mlkem768x25519-sha256) for both the server and client. */
#define DROPBEAR_SNTRUP761 1
#define DROPBEAR_MLKEM768 1

/* Agent forwarding uses Unix-domain sockets, which trinix lacks. */
#define DROPBEAR_SVR_AGENTFWD 0
#define DROPBEAR_CLI_AGENTFWD 0

/* trinix file names have at most 23 characters, and dropbear writes a
 * new key to NAME.tmpPID first */
#define DSS_PRIV_FILENAME "/etc/dropbear/dss_key"
#define RSA_PRIV_FILENAME "/etc/dropbear/rsa_key"
#define ECDSA_PRIV_FILENAME "/etc/dropbear/ecdsa_key"
#define ED25519_PRIV_FILENAME "/etc/dropbear/ed25519_key"

#define DEFAULT_PATH "/bin:/usr/bin"
#define DEFAULT_ROOT_PATH "/bin:/sbin:/usr/bin"

/* the login shell prints /etc/motd itself */
#define DO_MOTD 0

/* scp runs the client as /bin/ssh (install.sh puts dbclient there too) */
#define DROPBEAR_PATH_SSH_PROGRAM "/bin/ssh"
