# ports/bzip2/check.sh - the bzip2 port in trinix (tests/ports): a file
# compressed and back, a pipe both ways, -t on a good and a bad file.
printf 'line one\nстрока два\nline three\n' > a.txt
cp a.txt orig.txt
bzip2 a.txt; echo "bzip2 $?"
bzip2 -t a.txt.bz2; echo "test $?"
bzip2 -d a.txt.bz2; echo "bunzip2 $?"
cmp a.txt orig.txt && echo "round trip"
bzip2 -c orig.txt | bzip2 -dc
echo "not bzip2 data" > bad.bz2
bzip2 -t bad.bz2 2> /dev/null; echo "bad file status $?"
