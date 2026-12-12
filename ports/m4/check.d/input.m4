define(`pair', `$1/$2')dnl
args:pair(`one', `two')
ifelse(`alpha', `alpha', `ifelse-yes', `ifelse-no')
define-test:cli
ifdef(`cli', `yes', `no')
ifdef(`drop', `yes', `no')
include(`included.m4')dnl
divert(1)dnl
diverted line
divert(0)dnl
main line
undivert(1)dnl
eval:eval(2+3*4)
len:len(`привет')
index:index(`привет', `иве')
substr:substr(`привет', 2, 4)
translit:translit(`привет', `пив', `ПИВ')
changequote([,])dnl
quote:[quoted, text]
