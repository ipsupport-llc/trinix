# PWM(8)

## NAME

pwm - run the board's PWM outputs

## SYNOPSIS

    pwm
    pwm channel period high
    pwm channel off

## DESCRIPTION

**pwm** sets the VisionFive 2's PWM channels through pwm(4): channel 0
is header pin 32, channel 1 pin 33. Without arguments it shows both.
*period* and *high* take `s`, `ms`, `us` or `ns` (ns without one);
*high* may be a percentage of the period (`25%`).

## EXAMPLES

A hobby servo on pin 32 at its middle position (a 1.5 ms pulse every
20 ms):

    pwm 0 20ms 1500us

An LED on pin 33 at a quarter of its brightness, too fast to flicker:

    pwm 1 1ms 25%

Stop it:

    pwm 1 off

## SEE ALSO

pwm(4), gpioctl(8)
