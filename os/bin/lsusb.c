/* lsusb - list the USB devices in /proc/bus/usb, in the short form of
 * Linux's lsusb: Bus 001 Device 002: ID 2109:3431 Product string. */
#include <stdio.h>

int main(void)
{
    FILE *f = fopen("/proc/bus/usb", "r");
    if (!f) { perror("lsusb: /proc/bus/usb"); return 1; }
    char line[512], path[32], id[32], class[16], driver[32], product[128];
    int dev, speed;
    while (fgets(line, sizeof line, f)) {
        path[0] = id[0] = class[0] = driver[0] = product[0] = 0;
        dev = speed = 0;
        int n = sscanf(line, "path=%31s dev=%d speed=%d id=%31s class=%15s driver=%31s product=%127[^\n]",
                       path, &dev, &speed, id, class, driver, product);
        if (n < 6) continue;
        printf("Bus 001 Device %03d: ID %s", dev, id);
        if (product[0]) printf(" %s", product);
        printf("\n");
    }
    fclose(f);
    return 0;
}
