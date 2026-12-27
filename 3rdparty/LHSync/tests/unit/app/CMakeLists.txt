lhsync_add_test(NAME app
  SOURCES control_client_test.cpp instance_test.cpp update_test.cpp host_test.cpp overlay_test.cpp ico_test.cpp
    preview_ops_test.cpp
  LIBS lhsync_appcore)
# The tests read app/res/ relative to the repository root.
set_tests_properties(app PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
