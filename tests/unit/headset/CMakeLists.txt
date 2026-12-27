set(_lhsync_headset_tests blobs_test.cpp short_frame_test.cpp peers_test.cpp link_lines_test.cpp csid_vc_test.cpp
    relay_lines_test.cpp
    "${CMAKE_SOURCE_DIR}/headsets/common/peers.c" "${CMAKE_SOURCE_DIR}/headsets/common/link_lines.c"
    "${CMAKE_SOURCE_DIR}/headsets/common/relay_lines.c")
if(LHSYNC_LINUX)
  # lhsyncd with a fake headset, and the Steam Frame driver's relay on a fake driver context.
  list(APPEND _lhsync_headset_tests lhsyncd_test.cpp lhsyncd_fake.c frame_relay_test.cpp
       "${CMAKE_SOURCE_DIR}/headsets/frame/device/driver/relay.cpp")
endif()
lhsync_add_test(NAME headset SOURCES ${_lhsync_headset_tests} LIBS lhsync_core)
if(LHSYNC_LINUX)
  find_package(Threads REQUIRED)
  target_include_directories(test_headset SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/openvr/headers")
  target_link_libraries(test_headset PRIVATE Threads::Threads)
endif()
