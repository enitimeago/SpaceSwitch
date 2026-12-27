# test_setup: the headset setup against tools/fake_adb and the scripts of tests/fixtures/setup.
if(NOT TARGET fake_adb)
  return()
endif()
lhsync_add_test(NAME setup
  SOURCES setup_test.cpp parse_test.cpp
  LIBS lhsync_setup)
add_dependencies(test_setup fake_adb)
target_compile_definitions(test_setup PRIVATE "FAKE_ADB_PATH=\"$<TARGET_FILE:fake_adb>\"")
# The tests read tests/fixtures/setup/ relative to the repository root.
set_tests_properties(setup PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
