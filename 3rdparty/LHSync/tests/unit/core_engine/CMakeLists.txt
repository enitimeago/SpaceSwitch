lhsync_add_test(NAME core_engine SOURCES core_engine_test.cpp record_test.cpp LIBS lhsync_core)
target_compile_definitions(test_core_engine PRIVATE "LHSYNC_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
find_package(Threads REQUIRED)
target_link_libraries(test_core_engine PRIVATE Threads::Threads)
