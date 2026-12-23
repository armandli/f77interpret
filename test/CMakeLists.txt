include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(f77interpret_test f77interpret_test.cpp)
target_link_libraries(f77interpret_test PRIVATE
    GTest::gtest_main
    f77interpret_lib
    f77i_warnings
)

add_executable(parser_test parser_test.cpp parser_spec_test.cpp
    parser_control_test.cpp parser_io_test.cpp format_test.cpp
    parser_label_test.cpp parser_order_test.cpp resource_test.cpp
    repl_test.cpp include_test.cpp)
target_include_directories(parser_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(parser_test PRIVATE
    GTest::gtest_main
    f77interpret_lib
    f77i_warnings
)
target_compile_definitions(parser_test PRIVATE
    F77I_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/resource"
    F77I_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

include(GoogleTest)
gtest_discover_tests(f77interpret_test)
gtest_discover_tests(parser_test)

# --debug-parser CLI: AST on stdout for a valid file; exit code 1 and
# "<file>: error: line N: ..." for an invalid one.
add_test(NAME cli_debug_parser_prints_ast
    COMMAND f77interpret --debug-parser ${CMAKE_SOURCE_DIR}/resource/subroutine_2.f)
set_tests_properties(cli_debug_parser_prints_ast PROPERTIES
    PASS_REGULAR_EXPRESSION "TransUnit\n  Sub \\{ name=\"")
add_test(NAME cli_debug_parser_error_exit_code
    COMMAND f77interpret --debug-parser ${CMAKE_SOURCE_DIR}/resource/invalid_6.f)
set_tests_properties(cli_debug_parser_error_exit_code PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_debug_parser_error_message
    COMMAND f77interpret --debug-parser ${CMAKE_SOURCE_DIR}/resource/invalid_6.f)
set_tests_properties(cli_debug_parser_error_message PROPERTIES
    PASS_REGULAR_EXPRESSION "invalid_6\\.f: error: line 4: unexpected '\\)'")

# lexer errors name the 1-based line like parser errors (ADR-013)
add_test(NAME cli_debug_parser_lexer_error_line
    COMMAND f77interpret --debug-parser ${CMAKE_SOURCE_DIR}/resource/invalid_1.f)
set_tests_properties(cli_debug_parser_lexer_error_line PROPERTIES
    PASS_REGULAR_EXPRESSION
    "invalid_1\\.f: error: line 2: exceeds maximum column 72")

# INCLUDE through -I: test/include_host.f includes resource/interface_1.f
add_test(NAME cli_debug_parser_include_path
    COMMAND f77interpret --debug-parser -I ${CMAKE_SOURCE_DIR}/resource
        ${CMAKE_CURRENT_SOURCE_DIR}/include_host.f)
set_tests_properties(cli_debug_parser_include_path PROPERTIES
    PASS_REGULAR_EXPRESSION "Interface \\{ name=\"doc\" \\}")
add_test(NAME cli_debug_parser_include_missing
    COMMAND f77interpret --debug-parser
        ${CMAKE_CURRENT_SOURCE_DIR}/include_host.f)
set_tests_properties(cli_debug_parser_include_missing PROPERTIES
    PASS_REGULAR_EXPRESSION
    "include_host\\.f: error: line 4: cannot open included file 'interface_1\\.f'")

# A file without --debug-parser is parsed and the run ends with exit code 1;
# it never falls through to the REPL. stdin is a pipe that stays open (the
# hang this guards against: a FIFO opened read-write), and TIMEOUT fails the test if stdin is read.
add_test(NAME cli_file_no_repl
    COMMAND sh -c "f=$(mktemp -u) && mkfifo $f && exec 3<>$f && $<TARGET_FILE:f77interpret> ${CMAKE_SOURCE_DIR}/resource/subroutine_2.f < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_file_no_repl PROPERTIES TIMEOUT 10
    PASS_REGULAR_EXPRESSION
    "subroutine_2\\.f: error: executing a program is not implemented yet.*exit=1")
# without --debug-parser a syntax error is still reported
add_test(NAME cli_file_syntax_error
    COMMAND sh -c "f=$(mktemp -u) && mkfifo $f && exec 3<>$f && $<TARGET_FILE:f77interpret> ${CMAKE_SOURCE_DIR}/resource/invalid_6.f < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_file_syntax_error PROPERTIES TIMEOUT 10
    PASS_REGULAR_EXPRESSION
    "invalid_6\\.f: error: line 4: unexpected '\\)'.*exit=1")
add_test(NAME cli_file_debug_tokenizer_rejected
    COMMAND sh -c "f=$(mktemp -u) && mkfifo $f && exec 3<>$f && $<TARGET_FILE:f77interpret> --debug-tokenizer ${CMAKE_SOURCE_DIR}/resource/subroutine_2.f < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_file_debug_tokenizer_rejected PROPERTIES TIMEOUT 10
    PASS_REGULAR_EXPRESSION
    "error: --debug-tokenizer works in REPL mode only.*exit=1")

# CLI11 option handling (ADR-003): --help exits 0; an unknown option, a
# second positional or a bad --codepoint is a usage error, not a crash;
# each -I takes one path, so the next word is still the source file
add_test(NAME cli_help
    COMMAND f77interpret --help)
set_tests_properties(cli_help PROPERTIES
    PASS_REGULAR_EXPRESSION "-I,[ ]+--include-path.*--debug-parser")
add_test(NAME cli_unknown_option
    COMMAND sh -c "$<TARGET_FILE:f77interpret> --bogus 2>&1; echo exit=$?")
set_tests_properties(cli_unknown_option PROPERTIES PASS_REGULAR_EXPRESSION
    "The following argument was not expected: --bogus.*exit=109")
add_test(NAME cli_two_files
    COMMAND sh -c "$<TARGET_FILE:f77interpret> a.f b.f 2>&1; echo exit=$?")
set_tests_properties(cli_two_files PROPERTIES PASS_REGULAR_EXPRESSION
    "The following argument was not expected: b\\.f.*exit=109")
add_test(NAME cli_bad_codepoint
    COMMAND sh -c "$<TARGET_FILE:f77interpret> --codepoint UTF9 2>&1; echo exit=$?")
set_tests_properties(cli_bad_codepoint PROPERTIES PASS_REGULAR_EXPRESSION
    "--codepoint: UTF9 not in \\{ASCII,CODEPAGE,UTF8\\}.*exit=105")
add_test(NAME cli_include_path_then_file
    COMMAND f77interpret --debug-parser -I ${CMAKE_SOURCE_DIR}/test
        -I ${CMAKE_SOURCE_DIR}/resource ${CMAKE_CURRENT_SOURCE_DIR}/include_host.f)
set_tests_properties(cli_include_path_then_file PROPERTIES
    PASS_REGULAR_EXPRESSION "Interface \\{ name=\"doc\" \\}")

# REPL with --debug-parser: a script piped in; each block's AST on stdout, a
# block's error on stderr without ending the session.
add_test(NAME cli_repl_debug_parser
    COMMAND sh -c "$<TARGET_FILE:f77interpret> --debug-parser < ${CMAKE_CURRENT_SOURCE_DIR}/repl_session.txt 2>&1")
set_tests_properties(cli_repl_debug_parser PROPERTIES
    PASS_REGULAR_EXPRESSION "Do \\{ terminal=10 \\}.*error: line 8: unexpected end of statement.*Sub \\{ name=\"S\", params=\\[A\\] \\}.*Call \\{ name=\"S\", rtype=VOID \\}")
