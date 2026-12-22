# Architectural Decision Records

Record decisions that are NOT already captured by diagrams in `docs/memory/`.
Structural decisions (classes, interfaces, relationships, state machines, call flows) should be encoded
in `architecture.md` or the relevant diagram file instead of here.

Use ADRs for: technology choices, library selections, deployment strategies, data format decisions,
cross-cutting conventions, and decisions where the "why" is not evident from the diagram.

| ID | Context | Decision | Alternative | Consequence |
|----|---------|----------|-------------|-------------|
| ADR-001 | Need reproducible C++ build | CMake (C++23, no extensions) is the build system; root `Makefile` is a thin wrapper invoking `cmake`/`ctest` only | Hand-written Makefile; Meson; Bazel | All build logic lives in `CMakeLists.txt`; `Makefile` must not duplicate flags or sources |
| ADR-002 | Unit test framework | Google Test v1.14.0 via `FetchContent`, tests registered with `gtest_discover_tests` | Catch2; doctest; system-installed gtest | No local gtest install required; first configure needs network |
| ADR-003 | CLI argument parsing | Boost.Program_options (≥1.70) | CLI11; hand-rolled argv parsing | Boost is a required system dependency |
| ADR-004 | Compiler warnings | `f77i_warnings` INTERFACE target (`-Wall -Wextra -Wpedantic`) linked only by project targets; `F77I_WARNINGS_AS_ERRORS` opt-in `-Werror` | Global `CMAKE_CXX_FLAGS` | Third-party deps (gtest) are not subjected to project warning policy |
| ADR-005 | EOF token emission | `Lexer::tokenize()` does not emit `END_OF_FILE`; callers append it with `Lexer::append_eof()` | Always emit EOF in `tokenize()` | Lets REPL tokenize incrementally line-by-line; tests must call `append_eof()` when expecting EOF |
