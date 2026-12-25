# Project Configuration

Record non-secret configuration values: hostnames, ports, environment names, public API endpoints,
feature flags, timeouts, and limits.

**Never record**: passwords, private keys, OAuth secrets, connection strings with credentials,
or any authentication tokens.

## Build

| Key | Value | Notes |
|-----|-------|-------|
| C++ standard | 23 | `CMAKE_CXX_EXTENSIONS OFF` |
| Min CMake | 3.14 | |
| CLI11 | v2.7.2 | fetched via `FetchContent` |
| Google Test | v1.14.0 | fetched via `FetchContent` |
| Default build type | Debug | Makefile `BUILD_TYPE`, CMake `CMAKE_BUILD_TYPE` |
| Build dir | `build/` | Makefile `BUILD_DIR` |
| `F77I_BUILD_TESTS` | ON | CMake option |
| `F77I_WARNINGS_AS_ERRORS` | OFF | CMake option |

## Command line

| Key | Value | Notes |
|-----|-------|-------|
| `-I`, `--include-path` | directory, repeatable | INCLUDE search after the main file's directory, in the given order (ADR-038); `Config::include_paths` |
| `--debug-parser` | flag | print the AST of the file or of each REPL block; wins over the two below (`Config::debug_parser`) |
| `--debug-bytecode` | flag | print the bytecode of the file, or what each REPL block adds, without running it (`Config::debug_bytecode`) |
| `--debug-trace` | flag | value stack and instruction to stderr before each step (`Config::debug_trace`) |
| `--` | words after it | the arguments of the program (`Config::arguments`); the first is the file if none came before (ADR-003); argument 0 is the file's name, `f77interpret` in a session |

## Execution (ADR-047 to ADR-058)

| Key | Value | Notes |
|-----|-------|-------|
| Exit status | STOP code & 255, 0 without one | 1: syntax or compile error, no main program; 70: run-time error (`RUNTIME_ERROR_STATUS`). REPL: 0 at the end of input whatever errors its blocks had, 70 if a file cannot be closed |
| Static storage | 4294967295 bytes | `Compiler::MAX_STORAGE`, per program and for each COMMON block and EQUIVALENCE group; an item of EQUIVALENCE is at most so far from the start of its variable |
| Static storage of a session | 4294967295 bytes of address space, less if the system refuses, at least 16777216 | `VM::reserve_storage` (ADR-057); only pages in use take memory |
| Dense initial data | 64 bytes | equal DATA values that go on longer get a record of their own (`DENSE_BYTES`) |
| DATA of a program | 200000000 steps of implied DOs, 4000000 records with 268435456 bytes of values | `MAX_DATA_STEPS`, `MAX_DATA_RECORDS`, `MAX_DATA_BYTES`: a compile error beyond (ADR-049 (4)); a trip takes a step for each item and one for its end, so (A(I), I = 1, N) may give values to 100000000 elements |
| DATA of shared storage | 200000000 steps | `MAX_DATA_STEPS`: work to compare the values of variables that share storage, per program; a compile error beyond (ADR-054). Only windows of 4096 bytes (`SharedWindow::SIZE`) in which several variables have values count: two steps for each byte of a value there, and one for each run of values that spans a window looked at |
| Automatic array, CHARACTER length | 4294967295 bytes, 4294967294 characters | per object, checked on entry to the unit |
| Depth of calls | number of units | no recursion; run-time errors name the last 8 calls |
| Output buffer | 65536 bytes per unit | `UnitWriter::BUFFER_SIZE`; grows for a longer record of formatted output; each record is written at once on a terminal and on unit 0 |
| Input buffer | 65536 bytes per unit | `UnitReader::BUFFER_SIZE`; grows for a longer record; the first read after a move takes 4096 (`FIRST_READ`) |
| Longest record | 2147483647 bytes | `UnitWriter::MAX_RECORD`, formatted output: beyond it end of record (IOSTAT -2); `UnitReader::MAX_RECORD`: EFBIG |
| RECL= | 1 to 2147483647 bytes | needed with ACCESS='DIRECT'; the default of others has no limit, INQUIRE gives 9223372034707292159, 2147483647 in INTEGER*4 (`IoUnit::NO_RECL`) |
| Repeat count of list-directed input | 1 to 200000000 | `ListInput::MAX_REPEAT`, as libgfortran; 5010 beyond |
| Unformatted sequential records | 4 bytes before and after, little-endian; at most 2147483639 bytes in a part | `MarkedUnit::MAX_PART`, as libgfortran |
| Window of direct and unformatted files | 65536 bytes per unit | `FileBuffer::CAPACITY`; larger pieces go to the file directly; the first read after a move takes 4096 (`FIRST_READ`) |
| Units | 0 to 2147483647 | 0 is the error stream, 5 and 6 standard input and output; others are fort.N in the current directory without an OPEN |
| Scratch files | `TMPDIR`, `TMP`, `TEMP`, else `/tmp` | the first variable that is set names the directory; the file has no name once it is open |
| IOSTAT= values | 0; -1 end of the file, or more records than the internal file has; -2 record too short; errno of the system below 5000; 5001 statement that does not fit the unit, ENDFILE after the end; 5002 value or conflict of a specifier, REC= of no record; 5003 RECL= or REC= missing; 5005 no unit number; 5006 format or type of an item; 5007 ACTION= does not allow it; 5008 READ after the end; 5009 partial record marker; 5010 wrong value; 5011 value too large; 5015 WRITE beyond RECL=, direct access; 5016 unformatted record too short; 5017 file ends within an unformatted record; 5021 recursive I/O | `IoError`, those of libgfortran; ERR= takes the positive ones, END= only -1 |
| Status of CALL ABORT | 134 | `ABORT_STATUS`; CALL EXIT(I) gives I & 255 |
| Clock of SYSTEM_CLOCK | 1000 per second; 1000000000 if all arguments have 8 bytes, REAL ones included; none (rate 0) if one has fewer than 4 | as gfortran on macOS |
| Seed of RANDOM_SEED | 8 INTEGER*4 | `RandomState::SEED_SIZE`, as libgfortran |
| MALLOC | at most 1099511627776 bytes at once | 0 beyond, and when the system refuses |
| Commands of SYSTEM and EXECUTE_COMMAND_LINE | `/bin/sh -c` | with the environment of the interpreter |
| Compile option | `-ffp-contract=off` | two roundings for a*b+c |
