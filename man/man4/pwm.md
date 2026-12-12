# PWM(4)

## NAME

pwm - the board's PWM outputs

## SYNOPSIS

    #include <sys/pwm.h>

    /dev/pwm         (major 17; the VisionFive 2 only)

## DESCRIPTION

The JH7110's OpenCores PTC timers as PWM outputs on the 40-pin header:
channel 0 on pin 32 (GPIO46), channel 1 on pin 33 (GPIO59). The pins
are routed to the timers when the device is first used (gpio(4) then
shows them as `other`; their level still reads there). The timers
count the APB clock (49.5 MHz on the board), so a cycle may be from 2
counts (some 40 ns) to 2^32 (some 86 s). Root outside a jail only; the
node is there only on a board with the timers.

    struct pwm_state { long channel, period_ns, duty_ns, enabled; };

- `PWM_SET`: channel `channel` runs a cycle of `period_ns`, high for
  `duty_ns` of it (0 to `period_ns`), or stops when `enabled` is 0 (its
  pin low). EINVAL for a period the clock cannot count or a high time
  longer than it. The values it took, rounded to the clock, come back.
- `PWM_GET`: what `channel` does now.

## SEE ALSO

pwm(8), gpio(4)
