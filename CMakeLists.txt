cmake_minimum_required(VERSION 3.14)
project(f77interpret LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS
    Debug Release RelWithDebInfo MinSizeRel)
endif()

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(F77I_BUILD_TESTS "Build unit tests" ON)
option(F77I_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# CLI11: header-only command-line parser, pinned release (ADR-003)
include(FetchContent)
FetchContent_Declare(cli11
  GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
  GIT_TAG        v2.7.2
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(cli11)

# Compiler warnings applied to project targets only (not third-party deps).
add_library(f77i_warnings INTERFACE)
if(MSVC)
  target_compile_options(f77i_warnings INTERFACE /W4)
  if(F77I_WARNINGS_AS_ERRORS)
    target_compile_options(f77i_warnings INTERFACE /WX)
  endif()
else()
  target_compile_options(f77i_warnings INTERFACE -Wall -Wextra -Wpedantic)
  if(F77I_WARNINGS_AS_ERRORS)
    target_compile_options(f77i_warnings INTERFACE -Werror)
  endif()
endif()

add_subdirectory(src)

if(F77I_BUILD_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()
