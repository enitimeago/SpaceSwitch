lhsync_add_test(NAME stations
  SOURCES openhouse_room_test.cpp
  LIBS lhsync_sources lhsync_fake_room_lib)
if(TARGET lhsync_fake_room)
  add_dependencies(test_stations lhsync_fake_room)
  target_compile_definitions(test_stations PRIVATE "LHSYNC_FAKE_ROOM_EXE=\"$<TARGET_FILE:lhsync_fake_room>\"")
endif()
