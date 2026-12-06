# pass when ./hello builds and prints a line starting "hello, trinix"
cc -o hello src/hello.c || exit 1
./hello | grep -q '^hello, trinix'
