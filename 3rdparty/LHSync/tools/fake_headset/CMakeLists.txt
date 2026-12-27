# lhsync_fake_headset_lib: a headset part on loopback for the service tests.
add_library(lhsync_fake_headset_lib STATIC fake_headset.cpp)
target_link_libraries(lhsync_fake_headset_lib PUBLIC lhsync_core lhsync_platform)
