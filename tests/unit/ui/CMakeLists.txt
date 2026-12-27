lhsync_add_test(NAME ui
  SOURCES layout_test.cpp input_test.cpp model_test.cpp widgets_test.cpp
  LIBS lhsync_pages)
# The tests read tests/fixtures/pages/ relative to the repository root.
set_tests_properties(ui PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
