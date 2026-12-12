#!/bin/sh
set -e
printf 'Привет, мир!\nВторая строка с не-ASCII текстом.\n' > text
zstd -q -1 text
zstd -q -dc text.zst > back
cmp text back
echo 'level 1 round trip passed'

ln -s ../bin/zstd unzstd
./unzstd -c text.zst > back
cmp text back
echo 'unzstd decoded by name'

cp text many
cat many many > tmp; mv tmp many
cat many many > tmp; mv tmp many
cat many many > tmp; mv tmp many
cat many many > tmp; mv tmp many
cat many many > tmp; mv tmp many
cat many many > tmp; mv tmp many
zstd -q -1 many
zstd -q -dc many.zst > back
cmp many back
echo 'repeated data round trip passed'

zstd -q -19 -c text > high.zst
zstd -q -dc high.zst > back
cmp text back
echo 'level 19 round trip passed'

zstd -q -t text.zst
echo 'good stream passed -t'

cp text.zst damaged.zst
printf '\177' | dd of=damaged.zst bs=1 seek=10 conv=notrunc 2>/dev/null
status=0
zstd -q -t damaged.zst 2>/dev/null || status=$?
test "$status" != 0
echo 'damaged stream rejected'

cat text.zst high.zst > two.zst
ln -s ../bin/zstd zstdcat
./zstdcat two.zst > back
cat text text > twice
cmp twice back
echo 'zstdcat decoded two frames'

cat text | zstd -q -c > pipe.zst
cat pipe.zst | zstd -q -dc > back
cmp text back
echo 'pipe round trip passed'

zstd -l text.zst > listing 2>&1
grep -q 'text.zst' listing
echo 'listing reported the frame'

zstd -q -dc host.zst > back
cmp host.txt back
echo 'host archive matched'

zstd -q -19 -c skewed.txt > skewed-out.zst
cmp skewed.zst skewed-out.zst
echo 'level 19 compression matched host stream'
