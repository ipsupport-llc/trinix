#ifndef DOAS_CONFIG_H
#define DOAS_CONFIG_H

#include <limits.h>
#define USE_SHADOW 1
#define USE_TIMESTAMP 1
#define DOAS_CONF "/etc/doas.conf"
#define DOAS_CONF_DEFAULT "/pkg/share/doas/doas.conf"   /* the package's, while DOAS_CONF is absent */
#define UID_MAX INT_MAX
#define GID_MAX INT_MAX

#endif
