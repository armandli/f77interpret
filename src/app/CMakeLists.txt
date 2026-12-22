add_executable(f77interpret f77interpret.cpp)
target_link_libraries(f77interpret PRIVATE
    f77interpret_lib
    f77i_warnings
    Boost::program_options
)
