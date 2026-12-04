/* getconf.h - the names getconf knows on trinix. Upstream generates
 * this file (scripts/getconf.sh) from every name a libc might have;
 * trinix's is written by hand and lists only what trinix's libc
 * answers: the sysconf and pathconf names os/lib/posix.c handles, the
 * confstr one, and the constants of <limits.h> (TRINIX.md). trinix's
 * own file. */
static const struct var sysconf_l[] = {
	{ "ARG_MAX",            _SC_ARG_MAX },
	{ "CLK_TCK",            _SC_CLK_TCK },
	{ "OPEN_MAX",           _SC_OPEN_MAX },
	{ "PAGESIZE",           _SC_PAGESIZE },
	{ "PAGE_SIZE",          _SC_PAGE_SIZE },
	{ "LOGIN_NAME_MAX",     _SC_LOGIN_NAME_MAX },
	{ "HOST_NAME_MAX",      _SC_HOST_NAME_MAX },
	{ "_NPROCESSORS_CONF",  _SC_NPROCESSORS_CONF },
	{ "_NPROCESSORS_ONLN",  _SC_NPROCESSORS_ONLN },
};

static const struct var confstr_l[] = {
	{ "PATH",               _CS_PATH },
};

static const struct var limits_l[] = {
	{ "CHAR_BIT",           CHAR_BIT },
	{ "CHAR_MAX",           CHAR_MAX },
	{ "CHAR_MIN",           CHAR_MIN },
	{ "SCHAR_MAX",          SCHAR_MAX },
	{ "SCHAR_MIN",          SCHAR_MIN },
	{ "UCHAR_MAX",          UCHAR_MAX },
	{ "SHRT_MAX",           SHRT_MAX },
	{ "SHRT_MIN",           SHRT_MIN },
	{ "USHRT_MAX",          USHRT_MAX },
	{ "INT_MAX",            INT_MAX },
	{ "INT_MIN",            INT_MIN },
	{ "UINT_MAX",           UINT_MAX },
	{ "LONG_MAX",           LONG_MAX },
	{ "LONG_MIN",           LONG_MIN },
	{ "SSIZE_MAX",          SSIZE_MAX },
	{ "LINE_MAX",           LINE_MAX },
	{ "NZERO",              NZERO },
	{ "TTY_NAME_MAX",       TTY_NAME_MAX },
	{ "IOV_MAX",            IOV_MAX },
	{ "_POSIX_ARG_MAX",     _POSIX_ARG_MAX },
	{ "_POSIX_HOST_NAME_MAX", _POSIX_HOST_NAME_MAX },
	{ "_POSIX_LOGIN_NAME_MAX", _POSIX_LOGIN_NAME_MAX },
	{ "_POSIX_NAME_MAX",    _POSIX_NAME_MAX },
	{ "_POSIX_OPEN_MAX",    _POSIX_OPEN_MAX },
	{ "_POSIX_PATH_MAX",    _POSIX_PATH_MAX },
	{ "_POSIX2_LINE_MAX",   _POSIX2_LINE_MAX },
	{ "_XOPEN_PATH_MAX",    _XOPEN_PATH_MAX },
};

static const struct var pathconf_l[] = {
	{ "NAME_MAX",           _PC_NAME_MAX },
	{ "PATH_MAX",           _PC_PATH_MAX },
};
