/* sys/klog.h - the kernel log (dmesg reads it from /proc/kmsg). */
#ifndef _SYS_KLOG_H
#define _SYS_KLOG_H
#define KLOG_CLEAR  1          /* empty the log (root) */
#define KLOG_APPEND 2          /* add a line (root; what syslog() does) */
int klogctl(int op, char *buf, int len);
#endif
