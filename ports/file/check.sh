#!/bin/sh
set -e
export MAGIC=/root/port/file/bin/magic   # the suite puts the built database there (file_DATA); a package has /pkg/share/misc/magic
printf 'hello world\n' > ascii.txt
printf 'Привет, мир!\nВторая строка.\n' > utf8.txt
: > empty
mkdir -p dir
ln -s ascii.txt link
printf '#!/bin/sh\necho hello\n' > script
chmod 755 script
printf 'ascii.txt\nutf8.txt\nempty\ndir\nscript\nlink\ntiny.png\ntiny.pdf\n/bin/ls\nmade.gz\nmade.bz2\nmade.xz\nmade.zst\ntiny.zip\ntiny.asf\n' > names
echo '-- basic --'
file -f names
echo '-- brief --'
file -m ./minmagic -b ascii.txt
echo '-- mime --'
file -i ascii.txt utf8.txt empty dir script link tiny.png tiny.pdf /bin/ls
echo '-- encoding --'
file -m ./minmagic --mime-encoding ascii.txt utf8.txt empty tiny.png
echo '-- links --'
file -m ./minmagic -h link
file -m ./minmagic -L link
echo '-- list --'
printf 'ascii.txt\nutf8.txt\n' > names
file -m ./minmagic -f names
echo '-- missing --'
file -m ./minmagic nosuch 2>&1 || echo "status $?"
