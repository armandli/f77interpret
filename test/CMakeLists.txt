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

include(GoogleTest)
gtest_discover_tests(f77interpret_test)
