# f77interpret

A Fortran 77 interpreter supporting both legacy fixed-form column rules and a relaxed interpreter mode with no line-length limit.

## Building

Requires CMake 3.14+ and a C++23 compiler. CLI11 and Google Test are downloaded by the first configure.

The `Makefile` wraps CMake:

| Command | Effect |
|---------|--------|
| `make` | configure (if needed) + build, `Debug` by default |
| `make release` / `make debug` | reconfigure with that build type, then build |
| `make test` | build, then run all unit tests via `ctest` |
| `make run ARGS="file.f"` | build, then run the interpreter |
| `make configure` | re-run CMake configure |
| `make clean` / `make rebuild` | remove `build/` / clean + build |

Variables: `BUILD_DIR` (default `build`), `BUILD_TYPE` (default `Debug`), `JOBS`, `CMAKE_ARGS`
(e.g. `make configure CMAKE_ARGS="-DF77I_WARNINGS_AS_ERRORS=ON"`).

CMake options: `F77I_BUILD_TESTS` (default `ON`), `F77I_WARNINGS_AS_ERRORS` (default `OFF`).

Direct CMake usage:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
```

Outputs: `build/bin/f77interpret`, `build/bin/f77interpret_test`, `build/compile_commands.json`.

## Running

```sh
./build/bin/f77interpret file.f                # run a program
./build/bin/f77interpret                       # interactive REPL
./build/bin/f77interpret --debug-bytecode file.f # print the bytecode, do not run
./build/bin/f77interpret --debug-trace file.f  # trace each instruction to stderr
./build/bin/f77interpret --debug-parser file.f # print the file's AST
./build/bin/f77interpret --debug-parser        # REPL that prints the AST of each block
./build/bin/f77interpret --debug-tokenizer     # REPL that prints tokens
./build/bin/f77interpret --debug-bytecode      # REPL that prints bytecode
./build/bin/f77interpret --debug-trace         # REPL that traces its blocks
./build/bin/f77interpret -I inc -I lib file.f   # INCLUDE search paths
./build/bin/f77interpret file.f -- a -b 3      # arguments of the program
```

What follows `--` belongs to the program, which gets it with `GETARG` or
`GET_COMMAND_ARGUMENT`; `f77interpret -- file.f a -b 3` is the same. Argument
0 is the name of the file.

Programs run with all F77 types, arrays, control flow, `STOP`, `PAUSE`,
subroutines, functions and statement functions of the same file (arguments by
reference, adjustable and assumed-size arrays, procedures as arguments), the
intrinsic functions of F77 and GNU Fortran's for scalars, expressions and
assignments of whole arrays (`A = B*2 + SQRT(C)`, `SUM(A, MASK=A .GT. 0)`),
functions whose value is an array (`MATMUL`, `TRANSPOSE`, `RESHAPE`, `SPREAD`,
`PACK`, `UNPACK`, `CSHIFT`, `EOSHIFT`, `SHAPE`, `MAXLOC` and the like,
reductions with `DIM=`, `TRANSFER` to an array), array sections (`A(9:1:-2)`,
`M(I,:) = 0`, `C(:)(2:3)`) in expressions, assignments, arguments, input and
output lists, internal files and `DATA`, array constructors
(`[1,2,3]`, `(/ (I*I, I=1,N) /)`, `[REAL :: 1,X]`),
GNU Fortran's intrinsic subroutines (files, processes, time, environment,
random numbers, `FSEEK`), `COMMON`, `EQUIVALENCE` (with the storage layout of
gfortran), `SAVE`, `DATA`, `BLOCK DATA`, `ENTRY`, alternate returns, formatted
`READ`, `WRITE` and `PRINT` (`FORMAT` labels, constant and run-time formats,
or list-directed), on standard input and output, internal files, and
sequential and direct access files, formatted and unformatted (`OPEN`,
`CLOSE`, `INQUIRE`, `REWIND`, `BACKSPACE`, `ENDFILE`, `REC=`, `RECL=`,
`IOSTAT=`, `ERR=`, `END=`), with the values and bytes of gfortran; unformatted
files can be exchanged with its programs.
Not implemented yet, and reported with their line before anything runs:
vector subscripts (`A(IX)` with an array `IX`), array constructors in constant
expressions (`PARAMETER (N=SUM([1,2]))`) and arrays as `PARAMETER`s.

The exit status is the `STOP` code (0 without one), 1 for syntax errors and
unsupported features, and 70 for run-time errors, which name the line and,
within a procedure, the calls that lead there:

```
prog.f: runtime error: line 3: subscript 4 of dimension 1 of the array 'A' is outside its bounds 1:3
```

Variables start as zero, `CHARACTER` variables as blanks. A program may use
4 GiB of storage.

Expressions and implied DO lists may nest 512 levels deep (parentheses,
arguments, subscripts); deeper input is reported as `expression nested too
deeply (limit 512)`. Statement blocks and operator chains (a sum of any
number of terms) have no limit. In the `--debug-parser` output, lines
nested deeper than 100 levels keep the indentation of level 100 and start
with their depth, as in `[150] DoWhile`.

An `INCLUDE 'name'` line is replaced by the lines of the named file, looked
up in the main file's directory and then in each `-I` (`--include-path`)
directory in order, as gfortran does. Errors in included lines name the
file and its line (`inc/x.inc line 3: ...`). The REPL rejects `INCLUDE`.

### REPL

In the REPL a blank line ends a block, which runs at once as the next part of
one main program; a block that starts with `SUBROUTINE`, `FUNCTION` or
`BLOCK DATA` defines whole units:

```
      X = 2

      REAL FUNCTION TWICE(A)
      TWICE = 2 * A
      END

      PRINT *, TWICE(X)

   4.00000000
```

- Variables, declarations, labels, formats, open files and procedures stay.
  `COMMON`, `EQUIVALENCE` and type statements come before the first
  executable statement of the session, as in any program.
- A procedure may be defined again; earlier callers use the new one. Once it
  is in use, its type, `ENTRY`s and alternate returns must stay the same.
- A block with an error (`error: line 7: ...`) is discarded. After a run-time
  error (`runtime error: line 7: ...`) the session goes on with what the
  block did until then.
- `READ *`, `READ (5, ...)` and `PAUSE` take the lines after their block.
- `STOP` ends the session with its exit status, the end of input with 0.
- `--debug-tokenizer`, `--debug-parser` and `--debug-bytecode` print each
  block instead of running it.

A line starting with 1 to 5 digits and a blank is a
labelled statement (`10 CONTINUE`). Column 6 works as in a fixed-form
file, counting the columns of the input line, not of the prompt: a line
with five blanks and then a character other than a blank or `0` continues
the line before it, as does a TAB followed by a digit 1-9:

```
Y = 1 +
     $ 2
```

So do not indent a statement by exactly five blanks (`     X = 1` is a
continuation line); any other indentation is fine. Lines have no length
limit. A `GO TO` may branch back to a label of an earlier block: execution
goes on from there through the later blocks to the end of the present one. A
label it references must be defined by the end of its own block.

## Running Tests

```sh
make test
```

Unit tests use Google Test (`test/*_test.cpp`); each test case is registered
with CTest via `gtest_discover_tests`, plus CLI tests.
`test/programs/*.f` are run and compared with gfortran's output in `*.out`.
`test/resource_test.cpp` checks every sample in `resource/` against its
expected outcome (gfortran `-std=legacy -fsyntax-only` is the reference).

## Architecture

```mermaid
graph TD
    src["Fortran 77 source file / REPL blocks"]
    tokenizer["Lexer\n(fixed-form columns, tokens)"]
    parser["Parser\n(recursive descent: program units, statements,\nexpressions, labels, statement order)"]
    ast["AST + per-unit SymbolTable"]
    compiler["Compiler\n(storage layout, typed bytecode)"]
    vm["VM\n(stack machine, I/O units)"]

    src --> tokenizer --> parser --> ast --> compiler --> vm
```

### Key Abstractions

- `SourceFile` / `InteractiveSourceFile` tokenize a file or REPL blocks
  (`Lexer`).
- `Parser::parse()` turns a token vector into a `TransUnit` of program units
  (`Prog`, `Sub`, `Function`, `BlockData`), each with its `SymbolTable` and
  a nested statement body; `Parser::parse_block()` parses REPL blocks of one
  session. Errors are `syntax_error("line N: ...")`.
- `ASTPrinter` prints the tree (`--debug-parser`).
- `Compiler::compile()` turns the main program and the procedures it reaches
  into a `Chunk` of bytecode and initial data;
  what is not supported throws `compile_error`. `Disassembler` prints it.
  `Compiler::compile_block()` and `define_units()` add a REPL block to it.
- `VM::run()` executes a chunk on given streams and returns the exit status;
  errors are `execution_error("line N: ...")`. `VM::run_block()` runs what a
  REPL block added.

`docs/memory/architecture.md` holds the full class diagram and
`docs/memory/adr.md` the decisions (gfortran `-std=legacy` compatibility,
deliberate deviations).
