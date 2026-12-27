# The pass-through base station driver for Monado and WiVRn (Linux).
if(NOT LHSYNC_BUILD_MONADO_HOST)
  return()
endif()
add_library(lhsync_lighthouse_shim MODULE "${CMAKE_SOURCE_DIR}/hosts/lighthouse_shim/shim.cpp")
target_include_directories(lhsync_lighthouse_shim SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/openvr/headers")
set_target_properties(lhsync_lighthouse_shim PROPERTIES PREFIX "" OUTPUT_NAME "driver_lighthouse"
  CXX_VISIBILITY_PRESET hidden LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
find_package(Threads REQUIRED)
target_link_libraries(lhsync_lighthouse_shim PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
target_link_options(lhsync_lighthouse_shim PRIVATE "-Wl,-z,nodelete"
  "-Wl,--version-script=${CMAKE_SOURCE_DIR}/hosts/steamvr/exports.map" "-Wl,--no-undefined" "-static-libstdc++" "-static-libgcc")
