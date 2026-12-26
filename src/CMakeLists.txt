add_library(f77interpret_lib STATIC
    f77interpret.cpp
    app/descriptor_input.cpp
    app/repl.cpp
    app/run_file.cpp
    interp/array_layout.cpp
    interp/arith.cpp
    interp/byte_stream.cpp
    interp/calendar.cpp
    interp/chunk.cpp
    interp/compiler.cpp
    interp/compiler_array.cpp
    interp/compiler_call.cpp
    interp/compiler_check.cpp
    interp/compiler_constant.cpp
    interp/compiler_constructor.cpp
    interp/compiler_data.cpp
    interp/compiler_intrinsic.cpp
    interp/compiler_io.cpp
    interp/compiler_product.cpp
    interp/compiler_section.cpp
    interp/compiler_session.cpp
    interp/const_fold.cpp
    interp/const_math.cpp
    interp/direct_unit.cpp
    interp/disassembler.cpp
    interp/exact.cpp
    interp/file_buffer.cpp
    interp/format_code.cpp
    interp/format_input.cpp
    interp/format_output.cpp
    interp/intrinsics.cpp
    interp/io_unit.cpp
    interp/list_input.cpp
    interp/list_output.cpp
    interp/marked_unit.cpp
    interp/native_env.cpp
    interp/random_state.cpp
    interp/real_text.cpp
    interp/record_reader.cpp
    interp/record_writer.cpp
    interp/signal_queue.cpp
    interp/special_functions.cpp
    interp/system_calls.cpp
    interp/text_unit.cpp
    interp/unit_table.cpp
    interp/vm.cpp
    interp/vm_array.cpp
    interp/vm_call.cpp
    interp/vm_constructor.cpp
    interp/vm_io.cpp
    interp/vm_product.cpp
    interp/vm_section.cpp
    interp/vm_session.cpp
    lexer/lexer.cpp
    lexer/source_file.cpp
    lexer/interactive_source_file.cpp
    lexer/token_debug_printer.cpp
    parser/ast.cpp
    parser/ast_debug_printer.cpp
    parser/format.cpp
    parser/parser.cpp
    parser/parser_control.cpp
    parser/parser_const.cpp
    parser/parser_constructor.cpp
    parser/parser_io.cpp
    parser/parser_spec.cpp
    parser/storage_layout.cpp
    parser/symbol_table.cpp
    parser/typing.cpp
)
target_include_directories(f77interpret_lib PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/util
    ${CMAKE_SOURCE_DIR}/src/lexer
    ${CMAKE_SOURCE_DIR}/src/parser
    ${CMAKE_SOURCE_DIR}/src/app
    ${CMAKE_SOURCE_DIR}/src/interp
)
target_link_libraries(f77interpret_lib PRIVATE f77i_warnings)
# a*b+c is two roundings, as gfortran computes it, also on processors that
# could fuse them (ADR-047)
if(NOT MSVC)
  target_compile_options(f77interpret_lib PRIVATE -ffp-contract=off)
endif()

add_subdirectory(app)
