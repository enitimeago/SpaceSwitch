# lhsync_fake_room: writes an OpenHouse room mapping from a script.
add_library(lhsync_fake_room_lib STATIC room_writer.cpp)
target_link_libraries(lhsync_fake_room_lib PUBLIC lhsync_util)
if(NOT WIN32)
  target_link_libraries(lhsync_fake_room_lib PUBLIC rt)
endif()

add_executable(lhsync_fake_room main.cpp)
target_link_libraries(lhsync_fake_room PRIVATE lhsync_fake_room_lib lhsync_platform)
