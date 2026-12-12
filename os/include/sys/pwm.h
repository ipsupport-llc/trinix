/* sys/pwm.h - /dev/pwm (pwm(4)): the board's PWM outputs. Shared by the
 * kernel and userland (pwm(8)). Root outside a jail only. */
#ifndef _SYS_PWM_H
#define _SYS_PWM_H

struct pwm_state {
    long channel;               /* 0: header pin 32 (GPIO46), 1: pin 33 (GPIO59) */
    long period_ns;             /* one cycle */
    long duty_ns;               /* high in each cycle, 0..period_ns */
    long enabled;
};

#define PWM_SET 0x7001          /* struct pwm_state: apply (EINVAL for a period the clock cannot count) */
#define PWM_GET 0x7002          /* struct pwm_state: what .channel does now */
#define PWM_CHANNELS 2

#endif
