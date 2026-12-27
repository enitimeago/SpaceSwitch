# The base station driver link: LHSync's driver_lighthouse.so and the folder it is in, before a driver made up for it.
if(NOT TARGET lhsync_lighthouse_shim)
  return()
endif()
add_library(fake_lighthouse MODULE fake_lighthouse.cpp)
target_include_directories(fake_lighthouse SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/openvr/headers")
set_target_properties(fake_lighthouse PROPERTIES PREFIX "")
lhsync_add_test(NAME lighthouse_shim SOURCES shim_test.cpp LIBS lhsync_platform)
target_include_directories(test_lighthouse_shim SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/openvr/headers")
add_dependencies(test_lighthouse_shim lhsync_lighthouse_shim fake_lighthouse)
target_compile_definitions(test_lighthouse_shim PRIVATE "SHIM_PATH=\"$<TARGET_FILE:lhsync_lighthouse_shim>\""
                                                        "FAKE_PATH=\"$<TARGET_FILE:fake_lighthouse>\"")
