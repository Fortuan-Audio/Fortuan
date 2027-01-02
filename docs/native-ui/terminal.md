# The terminal

A command line inside Fortuan (Help > Terminal, or "terminal" in the palette). Code: `native/app/terminal/`, test:
`tests/terminal_test.cpp`.

- It runs Fortuan's own words and every command of the registry by its id. Never the computer's commands (Ilja, 31 Dec 2026).
- Several pasted lines never run by themselves: they are listed, `run` does them as one undo step. A paste with a computer
  command is refused whole; a paste may run by id only `transport.`, `view.`, `edit.` and `track.` commands.
- Its look is its own dark one in every theme; rows are whole, new lines slide in.
