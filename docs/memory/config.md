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
