[ -f squares.ty ] || exit 1
printf '1\n4\n9\n16\n25\n' > /tmp/want-squares
ty squares.ty > /tmp/got-squares 2>/dev/null || exit 1
cmp -s /tmp/want-squares /tmp/got-squares
