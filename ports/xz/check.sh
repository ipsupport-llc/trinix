#!/bin/sh
set -e
printf 'Привет, мир!\n' > text
xz -0 -k text
xz -t text.xz
xz -dc text.xz > back
cmp text back
echo 'preset 0 and CRC64 test passed'

xz -2 --check=crc32 -c text > second.xz
xz -dc second.xz > back
cmp text back
echo 'preset 2 and CRC32 round trip passed'

dd if=text.xz of=broken.xz bs=1 count=40 2>/dev/null
status=0
xz -t broken.xz 2>/dev/null || status=$?
test "$status" = 1
echo 'test rejected a truncated stream'

cat text.xz second.xz > two.xz
ln -s ../bin/xz xzcat
./xzcat two.xz > back
cat text text > twice
cmp twice back
echo 'xzcat decoded two streams'
xz --robot -l two.xz > listing
grep -q '^file	2	2	' listing
grep -q 'CRC32,CRC64' listing
echo 'listing reported two streams and two blocks with CRC32 and CRC64'

cat text | xz -0 -c > pipe.xz
cat pipe.xz | xz -dc > back
cmp text back
echo 'pipe round trip passed'

xz -dc host.xz > back
cmp host.txt back
echo 'host SHA-256 archive matched'

tar -cJf archive.tar.xz text
mkdir extracted
(cd extracted && tar -xJf ../archive.tar.xz)
cmp text extracted/text
echo 'tar -J round trip passed'

# a tar of 30 KB of a public-domain word list (Webster's 2nd, 1934,
# as /usr/share/dict/words) at the default level: the decoder meets a
# distance of rep0 - symbol - 1 == -1, whose assertion did not wrap on
# trivm and aborted (lzma_decoder.c)
tar -cf words.tar words.txt
xz -c words.tar > words.tar.xz 2> words.err   # trivm: the dictionary is cut to fit the memory limit
grep -v 'Adjusted LZMA2 dictionary size' words.err >&2 || :   # 1: nothing else said
xz -t words.tar.xz
xz -dc words.tar.xz | cmp words.tar -
echo 'default level on 30 KB of words passed'
# the owner carried over by fchown(2): a file of uid 1000 compressed by root
echo owned > owned.txt
chown 1000 owned.txt
xz -1 -k owned.txt
echo "owner of owned.txt.xz: $(ls -ln owned.txt.xz | awk '{print $3}')"
