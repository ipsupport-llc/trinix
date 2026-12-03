# LUA(1)

## NAME

lua - the Lua 5.4 interpreter

## SYNOPSIS

    lua [-e STAT] [-i] [-l MOD | -l G=MOD] [-v] [-E] [-W] [SCRIPT [ARG...]]
    lua -

## DESCRIPTION

**lua** runs SCRIPT, a file of Lua code, with ARG... in the global
table `arg`; without a script it reads statements at a prompt (on a
terminal) or the program from its input. Lua is a small scripting
language with tables, closures, coroutines and a garbage collector;
the language and its libraries are described at
https://www.lua.org/manual/5.4/.

## OPTIONS

- **-e** *STAT*: run the string STAT.
- **-i**: go on at the prompt after SCRIPT.
- **-l** *MOD*: require the library MOD into the global MOD;
  **-l** *G=MOD* into the global G.
- **-v**: print the version.
- **-E**: ignore the LUA_INIT, LUA_PATH and LUA_CPATH variables.
- **-W**: turn warnings on.
- **--**: stop handling options; **-**: run the standard input.

## ENVIRONMENT

- **LUA_INIT_5_4**, **LUA_INIT**: Lua code (or @FILE) run before
  anything else.
- **LUA_PATH**, **LUA_CPATH**: where require looks for modules.

## EXAMPLES

    lua -e 'print(2^10)'
    lua script.lua one two

## STANDARDS

Not in POSIX. Lua 5.4.7, a package on trinix (`pkg install lua`, then
/pkg/bin/lua); luac is not built, and neither is loading C modules
(require finds Lua files only). On trivm floats are ternary doubles
(no -0.0; an overflow does not give inf; `%a` is not supported), a
script is read as UTF-8 and print turns it back into code points, and
a character holds code points up to U+2671. Lua is under the MIT
license (ports/lua/LICENSE).

## SEE ALSO

pkg(8), sh(1)
