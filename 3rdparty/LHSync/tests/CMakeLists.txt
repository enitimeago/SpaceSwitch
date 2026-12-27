# Unit tests (doctest).
if(NOT LHSYNC_BUILD_TESTS)
  return()
endif()
enable_testing()

add_library(lhsync_doctest_main STATIC "${CMAKE_CURRENT_SOURCE_DIR}/doctest_main.cpp")

function(lhsync_add_test)
  cmake_parse_arguments(T "" "NAME" "SOURCES;LIBS" ${ARGN})
  if(NOT T_NAME OR NOT T_SOURCES)
    message(FATAL_ERROR "lhsync_add_test: NAME and SOURCES are required")
  endif()
  add_executable(test_${T_NAME} ${T_SOURCES})
  target_link_libraries(test_${T_NAME} PRIVATE lhsync_doctest_main ${T_LIBS})
  add_test(NAME ${T_NAME} COMMAND test_${T_NAME})
endfunction()

file(GLOB _lhsync_test_lists CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/unit/*/CMakeLists.txt")
list(SORT _lhsync_test_lists)
foreach(_list IN LISTS _lhsync_test_lists)
  get_filename_component(_dir "${_list}" DIRECTORY)
  add_subdirectory("${_dir}")
endforeach()
