lhsync_add_test(NAME service
  SOURCES units_test.cpp relay_test.cpp service_test.cpp
  LIBS lhsync_fake_headset_lib lhsync_fake_host_lib lhsync_fake_room_lib lhsync_service lhsync_pages)
target_compile_definitions(test_service PRIVATE "LHSYNC_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
