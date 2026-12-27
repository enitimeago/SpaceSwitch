# lhsync_fake_host_lib: FakeHost and its script parser. lhsync_fake_host: a Service with a FakeHost on loopback.
add_library(lhsync_fake_host_lib STATIC fake_host.cpp)
target_link_libraries(lhsync_fake_host_lib PUBLIC lhsync_util lhsync_platform)

add_executable(lhsync_fake_host main.cpp)
target_link_libraries(lhsync_fake_host PRIVATE lhsync_fake_host_lib lhsync_service)
