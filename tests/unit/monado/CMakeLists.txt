if(NOT TARGET lhsync_monado_host OR NOT TARGET lhsync_fake_host_lib)
  return()
endif()
lhsync_add_test(NAME monado
  SOURCES conformance_test.cpp host_test.cpp lighthousedb_test.cpp manifest_test.cpp session_test.cpp
  LIBS lhsync_monado_host lhsync_fake_host_lib)
target_compile_definitions(test_monado PRIVATE "LHSYNC_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
