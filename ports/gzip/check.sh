# ports/gzip/check.sh - the gzip port in trinix (tests/ports): a file
# compressed and back, a pipe both ways, a damaged file refused.
printf 'line one\nстрока два\nline three\n' > a.txt
cp a.txt orig.txt
gzip -9 a.txt; echo "gzip $?"
[ -f a.txt ] || echo "a.txt is gone"
[ -f a.txt.gz ] && echo "a.txt.gz is there"
gzip -d a.txt.gz; echo "gunzip $?"
cmp a.txt orig.txt && echo "round trip"
gzip -c orig.txt | gzip -dc
echo "not gzip data" > bad.gz
gzip -d bad.gz 2> /dev/null; echo "bad file status $?"
