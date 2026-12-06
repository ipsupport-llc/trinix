#ifndef RV_POWER_H
#define RV_POWER_H

#define JH7110_WDT_SPAN 0xc04
#define JH7110_SYSCRG_SPAN 0x318
#define JH7110_AON_GPIO_SPAN 8
#define JH7110_AON_NGPIO 4

void rv_system_reset(long code, int jh7110, long wdt, long crg);
void rv_power_console(const char *msg);
void rv_heartbeat_output(long gpio, int pin, int active_low, int on);
int rv_heartbeat_level(long now, long load);
void rv_heartbeat_restart(void);

#endif
