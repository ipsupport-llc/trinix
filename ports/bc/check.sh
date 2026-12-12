#!/bin/sh
set -e
unset BC_ENV_ARGS BC_LINE_LENGTH DC_ENV_ARGS DC_LINE_LENGTH POSIXLY_CORRECT

printf '%s\n' '2^200' 'scale=50; 1/7' | bc
printf '%s\n' 'scale=20; s(1); e(1)' | bc -l
bc cube.bc </dev/null
printf '%s\n' 'initial=seed; a=irand(1000); seed=initial; a==irand(1000)' | bc
printf '%s\n' '7 3 - p 6 * p 9 f' | dc

rc=0
printf '%s\n' '1/0' | bc || rc=$?
printf 'divide by zero exit %s\n' "$rc"
test "$rc" -eq 1
