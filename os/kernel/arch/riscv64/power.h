#ifndef RV_POWER_H
#define RV_POWER_H

#define JH7110_I2C0_BASE 0x10030000
#define JH7110_I2C5_BASE 0x12050000
#define JH7110_SPI0_BASE 0x10060000
#define JH7110_I2C5_CLK 143
#define JH7110_I2C5_RST 81
int rv_pmic_i2c_ready(long crg);       /* power.c: I2C5's clock on and out of reset */
int rv_crg_on(long crg, int clk, int rst);   /* power.c: SYSCRG clock clk on, reset rst off: 1, else 0 */

#define JH7110_WDT_SPAN 0xc04
#define JH7110_SYSCRG_SPAN 0x318
#define JH7110_AON_GPIO_SPAN 8
#define JH7110_AON_NGPIO 4

void rv_system_reset(long code, int jh7110, long wdt, long crg, int pmic_i2c);
void rv_power_console(const char *msg);
void rv_heartbeat_output(long gpio, int pin, int active_low, int on);
int rv_heartbeat_level(long now, long load);
void rv_heartbeat_restart(void);
int rv_watchdog_start(long wdt, long crg);
void rv_watchdog_feed(long wdt);
void rv_watchdog_stop(long wdt);

#endif
