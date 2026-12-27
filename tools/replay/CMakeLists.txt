# lhsync_replay: runs a recording through the engine; --gravity runs its W lines through the gravity filter.
add_executable(lhsync_replay main.cpp gravity_replay.cpp metrics.cpp)
target_link_libraries(lhsync_replay PRIVATE lhsync_core)
