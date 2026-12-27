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

add_executable(interp_test array_expression_test.cpp array_function_test.cpp
    association_test.cpp
    call_test.cpp
    compiler_test.cpp constructor_test.cpp data_test.cpp
    direct_test.cpp exact_test.cpp file_test.cpp format_input_test.cpp
    format_output_test.cpp inquire_test.cpp intrinsic_test.cpp
    list_input_test.cpp list_output_test.cpp parameter_array_test.cpp
    real_text_test.cpp
    record_reader_test.cpp record_writer_test.cpp section_test.cpp
    session_test.cpp
    system_test.cpp unformatted_test.cpp vector_subscript_test.cpp
    vm_test.cpp)
target_include_directories(interp_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(interp_test PRIVATE
    GTest::gtest_main
    f77interpret_lib
    f77i_warnings
)
target_compile_definitions(interp_test PRIVATE
    F77I_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

include(GoogleTest)
gtest_discover_tests(f77interpret_test)
gtest_discover_tests(parser_test)
gtest_discover_tests(interp_test)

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

# A file runs as a program and never falls through to the REPL. stdin is a
# pipe that stays open (the shell holds its write end), so a REPL would
# block and hit the timeout.
add_test(NAME cli_file_no_repl
    COMMAND sh -c "f=$(mktemp -u) && mkfifo $f && exec 3<>$f && $<TARGET_FILE:f77interpret> ${CMAKE_SOURCE_DIR}/resource/subroutine_2.f < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_file_no_repl PROPERTIES TIMEOUT 10
    PASS_REGULAR_EXPRESSION
    "subroutine_2\\.f: error: the file has no main program.*exit=1")
# execution: stdout and stderr in order, the STOP code or 70 after a
# run-time error as the exit status, 1 for what is not supported
add_test(NAME cli_run_stop_code
    COMMAND sh -c "$<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_stop.f 2>&1; echo exit=$?")
set_tests_properties(cli_run_stop_code PROPERTIES
    PASS_REGULAR_EXPRESSION "^ main           3\nSTOP 3\nexit=3\n$")
add_test(NAME cli_run_runtime_error
    COMMAND sh -c "$<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_error.f 2>&1; echo exit=$?")
set_tests_properties(cli_run_runtime_error PROPERTIES
    PASS_REGULAR_EXPRESSION
    "^ before\n[^\n]*run_error\\.f: runtime error: [^\n]*run_error\\.inc line 2: integer division by zero\nexit=70\n$")
add_test(NAME cli_run_stdout_only
    COMMAND sh -c "$<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_error.f 2>/dev/null")
set_tests_properties(cli_run_stdout_only PROPERTIES
    PASS_REGULAR_EXPRESSION "^ before\n$")
# READ from standard input: a pipe has no way back, a file does
add_test(NAME cli_run_reads_pipe
    COMMAND sh -c "printf '1\\n2\\n3\\n' | $<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_read.f 2>&1; echo exit=$?")
set_tests_properties(cli_run_reads_pipe PROPERTIES
    PASS_REGULAR_EXPRESSION
    "^           1           2          29           3          -1\nexit=0\n$")
add_test(NAME cli_run_reads_file
    COMMAND sh -c "f=$(mktemp) && printf '1\\n2\\n3\\n' > $f && $<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_read.f < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_run_reads_file PROPERTIES
    PASS_REGULAR_EXPRESSION
    "^           1           2           0           1           0\nexit=0\n$")
# the handler runs while READ waits
add_test(NAME cli_run_alarm_ends_read
    COMMAND sh -c "f=$(mktemp -u) && mkfifo $f && exec 3<>$f && $<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_alarm.f < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_run_alarm_ends_read PROPERTIES TIMEOUT 10
    PASS_REGULAR_EXPRESSION "^ TIMEOUT\nSTOP 4\nexit=4\n$")
# list-directed READ waits for no line that it has no item for: the pipe
# stays open
add_test(NAME cli_run_reads_open_pipe
    COMMAND sh -c "f=$(mktemp -u) && mkfifo $f && exec 3<>$f && printf \"1 2 3\\n'a\\nb'\\n4\\n\" >&3 && $<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_list.f < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_run_reads_open_pipe PROPERTIES TIMEOUT 10
    PASS_REGULAR_EXPRESSION
    "^           1           2 ab           4\nexit=0\n$")
# a standard stream that is closed at the start: its descriptor goes to no
# file of the program
foreach(closed "1 >&-" "2 2>&-" "0 <&-" "012 <&- >&- 2>&-")
  separate_arguments(closed)
  list(POP_FRONT closed name)
  list(JOIN closed " " closed)
  add_test(NAME cli_run_closed_${name}
      COMMAND sh -c "d=$(mktemp -d) && cd $d && (exec </dev/null >/dev/null 2>&1 ${closed}; exec $<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/run_closed.f); cat named fort.12; rm -r $d")
  set_tests_properties(cli_run_closed_${name} PROPERTIES
      PASS_REGULAR_EXPRESSION "^record 1\nrecord 2\nrecord 1 record 2 -1\n$")
endforeach()
add_test(NAME cli_run_unsupported
    COMMAND sh -c "$<TARGET_FILE:f77interpret> ${CMAKE_CURRENT_SOURCE_DIR}/include_host.f -I ${CMAKE_SOURCE_DIR}/resource 2>&1; echo exit=$?")
set_tests_properties(cli_run_unsupported PROPERTIES
    PASS_REGULAR_EXPRESSION
    "include_host\\.f: error: line 6: the procedure 'DOC' is not defined in the file\nexit=1\n$")
add_test(NAME cli_debug_bytecode
    COMMAND f77interpret --debug-bytecode ${CMAKE_CURRENT_SOURCE_DIR}/run_stop.f)
set_tests_properties(cli_debug_bytecode PROPERTIES
    PASS_REGULAR_EXPRESSION
    "^storage 4 bytes, stack 2 slots\n       0  N .4 bytes.\n000000     3  CONST_I      3\n"
    FAIL_REGULAR_EXPRESSION "main  ")
add_test(NAME cli_debug_trace
    COMMAND sh -c "$<TARGET_FILE:f77interpret> --debug-trace ${CMAKE_CURRENT_SOURCE_DIR}/run_stop.f 2>&1 >/dev/null")
set_tests_properties(cli_debug_trace PROPERTIES
    PASS_REGULAR_EXPRESSION
    "^          . .\n000000     3  CONST_I      3\n          . 3 .\n")
# the same without a file: each block of the session
add_test(NAME cli_repl_debug_bytecode
    COMMAND sh -c "echo 'STOP 3' | $<TARGET_FILE:f77interpret> --debug-bytecode 2>&1; echo exit=$?")
set_tests_properties(cli_repl_debug_bytecode PROPERTIES
    PASS_REGULAR_EXPRESSION "stack 1 slots\n000000     1  CONST_I      3\n.*exit=0")
add_test(NAME cli_repl_debug_trace
    COMMAND sh -c "echo 'STOP 3' | $<TARGET_FILE:f77interpret> --debug-trace 2>&1; echo exit=$?")
set_tests_properties(cli_repl_debug_trace PROPERTIES
    PASS_REGULAR_EXPRESSION "000002     .  STOP_I\nSTOP 3\nexit=3")
# a READ and the session share a pipe that stays open: nothing waits for more
add_test(NAME cli_repl_reads_open_pipe
    COMMAND sh -c "f=$(mktemp -u) && mkfifo $f && exec 3<>$f && printf 'READ *, I\n\n4 rest\nPRINT *, I\nSTOP 5\n\n' >&3 && $<TARGET_FILE:f77interpret> < $f 2>&1; echo exit=$?; rm -f $f")
set_tests_properties(cli_repl_reads_open_pipe PROPERTIES TIMEOUT 10
    PASS_REGULAR_EXPRESSION "           4\nSTOP 5\nexit=5\n$")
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
# what follows -- is the program's (ADR-003)
add_test(NAME cli_program_arguments
    COMMAND sh -c "f=$(mktemp) && printf '      CHARACTER*9 C\n      DO 1 I = 0, IARGC()\n      CALL GETARG(I, C)\n    1 IF (I .GT. 0) PRINT *, C\n      END\n' > $f; $<TARGET_FILE:f77interpret> $f -I . -- a.f '-I b' -- --help; $<TARGET_FILE:f77interpret> -- $f x; $<TARGET_FILE:f77interpret> $f; echo exit=$?; rm -f $f")
set_tests_properties(cli_program_arguments PROPERTIES PASS_REGULAR_EXPRESSION
    "^ a\\.f      \n -I b     \n --       \n --help   \n x        \nexit=0\n$")
# the output of a command comes after what the program has written before it
add_test(NAME cli_system_output_order
    COMMAND sh -c "f=$(mktemp) && printf '      PRINT *, 1\n      CALL SYSTEM(\"echo 2\")\n      PRINT *, 3\n      CALL EXECUTE_COMMAND_LINE(\"echo 4\")\n      PRINT *, 5\n      END\n' > $f; $<TARGET_FILE:f77interpret> $f; rm -f $f")
set_tests_properties(cli_system_output_order PROPERTIES PASS_REGULAR_EXPRESSION
    "^           1\n2\n           3\n4\n           5\n$")
# standard output has offsets when it is a file; one that is open for
# appending keeps what it had, and FTELL is its size
add_test(NAME cli_seek_output
    COMMAND sh -c "d=$(mktemp -d) && f=${CMAKE_CURRENT_SOURCE_DIR}/seek_output.f; $<TARGET_FILE:f77interpret> $f 2>&1 > $d/new; cat $d/new; echo old > $d/old; $<TARGET_FILE:f77interpret> $f 2>&1 >> $d/old; cat $d/old; rm -r $d")
set_tests_properties(cli_seek_output PROPERTIES PASS_REGULAR_EXPRESSION
    "^          13                   13  APPEND  \n           0          15                   15\n           9           0           0\n           5\n          17                   17  ASIS    \n           0          30                   30\n           9           0          22\nold\n         123\n           4\n           5\n           6\n$")
# a device ends anywhere
add_test(NAME cli_endfile_null_device
    COMMAND sh -c "f=$(mktemp) && printf '      PRINT *, 1\n      ENDFILE 6\n      OPEN (10, FILE=\"/dev/null\")\n      WRITE (10, *) 1\n      ENDFILE (10, IOSTAT=I)\n      CLOSE (10)\n      OPEN (10, FILE=\"/dev/null\", ACTION=\"READ\")\n      ENDFILE (10, IOSTAT=J)\n      WRITE (0, *) I, J\n      END\n' > $f; $<TARGET_FILE:f77interpret> $f 2>&1 > /dev/null; echo exit=$?; rm -f $f")
set_tests_properties(cli_endfile_null_device PROPERTIES
    PASS_REGULAR_EXPRESSION "^           0          22\nexit=0\n$")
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
