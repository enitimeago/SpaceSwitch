# lhsync_sources: service/stations/*.cpp and service/imu/*.cpp, the station sources and IMU providers.
lhsync_add_target(lhsync_sources STATIC
  GLOBS "service/stations/*.cpp" "service/imu/*.cpp"
  LIBS lhsync_gravity lhsync_platform lhsync_util)

# lhsync_service: service/*.cpp, linked to lhsync_sources, lhsync_core and lhsync_platform.
lhsync_add_target(lhsync_service STATIC
  GLOBS "service/*.cpp"
  LIBS lhsync_sources lhsync_core lhsync_platform)
