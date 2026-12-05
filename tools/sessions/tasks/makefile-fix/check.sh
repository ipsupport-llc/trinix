# pass when make builds prog and it prints "done"
make > /dev/null || exit 1
[ -x ./prog ] || exit 1
[ "$(./prog)" = "done" ]
