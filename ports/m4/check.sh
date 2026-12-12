# m4 as a user runs it: -D and -U, macros with arguments, conditionals,
# an include, diversions, arithmetic, Cyrillic text and changed quotes;
# then a bad eval and its exit status.
m4 -Dcli=defined -Ddrop=gone -Udrop input.m4
echo "mainrc:$?"
m4 bad.m4
echo "badrc:$?"
exit 0
