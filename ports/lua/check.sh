# ports/lua/check.sh - the lua port in trinix (tests/ports): numbers,
# strings, a script file, Cyrillic text, an error's exit status.
lua -e 'print(2^10, 7 // 2, 7 % 3, string.format("%5.2f", math.pi))'
lua -e 'local t = {} for w in ("one two three"):gmatch("%a+") do t[#t + 1] = w:upper() end print(table.concat(t, ","))'
printf 'local s = "привет, мир"\nprint(s)\nprint(#s)\n' > hello.lua
lua hello.lua
lua -e 'error("boom")' 2> err.txt; echo "error status $?"
grep -c boom err.txt
