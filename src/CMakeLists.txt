add_library(f77interpret_lib STATIC
    f77interpret.cpp
    app/repl.cpp
    lexer/lexer.cpp
    lexer/source_file.cpp
    lexer/interactive_source_file.cpp
    lexer/token_debug_printer.cpp
    parser/ast_debug_printer.cpp
    parser/format.cpp
    parser/parser.cpp
    parser/parser_control.cpp
    parser/parser_const.cpp
    parser/parser_io.cpp
    parser/parser_spec.cpp
    parser/symbol_table.cpp
    parser/typing.cpp
)
target_include_directories(f77interpret_lib PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/util
    ${CMAKE_SOURCE_DIR}/src/lexer
    ${CMAKE_SOURCE_DIR}/src/parser
    ${CMAKE_SOURCE_DIR}/src/app
)
target_link_libraries(f77interpret_lib PRIVATE f77i_warnings)

add_subdirectory(app)
