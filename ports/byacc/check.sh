#!/bin/sh
set -eu

yacc -d -v calc.y
grep '^#define NUMBER 300$' y.tab.h
grep '^state 0$' y.output
grep -xF '/* Résultat du calcul. */' y.tab.c
cc -o calc y.tab.c

printf '%s\n' '2 + 3 * 4' | ./calc
printf '%s\n' '(2 + 3) * 4' | ./calc
printf '%s\n' '-(12 - 5) * 2' | ./calc
if printf '%s\n' '2 + )' | ./calc; then
    echo 'calculator accepted a syntax error' >&2
    exit 1
else
    [ "$?" -eq 1 ]
fi
