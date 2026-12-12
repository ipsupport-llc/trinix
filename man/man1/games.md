# GAMES(1)

## NAME

games - snake, mines, 2048, tictactoe, hangman and guess

## SYNOPSIS

    pkg install games
    snake
    mines [easy | medium | hard]
    2048
    tictactoe
    hangman
    guess

## DESCRIPTION

Small terminal games, written in Tryton; their source is in the trinix
tree under pkg/src/games. **snake**, **mines** and **2048** take the
whole screen (term in docs/TRYTON-LIB.md); the others read lines.
Each quits on **q**, or at the end of its input.

- **snake**: steer with the arrow keys or **h j k l**; eat the food
  (`*`) to grow and score, and keep off the walls and your own body. It
  speeds up as it grows. **p** pauses; after a game **r** starts
  another. It needs a 42x23 terminal.
- **mines**: minesweeper. Move with the arrow keys or **h j k l**;
  **space** or **Enter** opens a square, **f** flags one. Opening a
  number whose mines are all flagged opens the rest of its neighbours.
  The first square opened is never a mine, nor are its neighbours. The
  clock starts there. **n** starts a new game. Levels: easy (9x9, 10
  mines, the default), medium (16x16, 40), hard (16x30, 99).
- **2048**: the arrow keys or **h j k l** slide every tile; two equal
  tiles that meet join into one of twice the value. A new 2 (or, one
  time in ten, a 4) appears after each move. **u** takes back a move
  (up to twenty), **r** starts again.
- **tictactoe**: you are X; a move is a row and a column, `2 3`. The
  machine plays O by a full search of the game, so it never loses.
- **hangman**: guess the word one letter at a time, in either case;
  six misses hang you.
- **guess**: guess the number from 1 to 100 in ten tries, told too
  high or too low each time.

## EXIT STATUS

0 when a game ends or is quit normally; 1 when **guess** or
**hangman** is lost, a line game is quit early or loses its input, or a
full-screen game has no terminal; 2 for a bad argument.

## ENVIRONMENT

- `GAMES_SEED`: a number that seeds random (the same game every time,
  as the tests use it).

## SEE ALSO

pkg(8)
