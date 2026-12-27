# test_platform has its own main: "--child <file> <ms>" runs the child of the process test, anything else runs doctest.
add_executable(test_platform main.cpp platform_test.cpp endpoint_test.cpp)
target_link_libraries(test_platform PRIVATE lhsync_platform)
add_test(NAME platform COMMAND test_platform)
