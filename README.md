# f77interpret

A Fortran 77 interpreter supporting both legacy fixed-form column rules and a relaxed interpreter mode with no line-length limit.

## Building

Requires CMake 3.14+, a C++23 compiler, and Boost 1.70+ (with the `program_options` component).
Google Test is fetched automatically at configure time.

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
./build/bin/f77interpret [file.f]   # no file -> interactive REPL
```

## Running Tests

```sh
make test
```

Unit tests use Google Test (`test/f77interpret_test.cpp`); each test case is registered with CTest via `gtest_discover_tests`.

## Architecture

The project is in early development. No interfaces or abstract classes are defined yet. Planned components based on the current roadmap:

```mermaid
graph TD
    src["Fortran 77 source file"]
    tokenizer["Tokenizer\n(parse fixed-form columns and tokens)"]
    parser["Parser\n(fixed-form and relaxed interpreter mode)"]
    interpreter["Interpreter"]

    src --> tokenizer --> parser --> interpreter
```

### Key Abstractions

No public interfaces are defined yet. Architecture documentation will be updated in `docs/memory/architecture.md` as the tokenizer and parser are implemented.
