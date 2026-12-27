# lhsync_platform: platform/*.cpp plus platform/win/** (Windows) or platform/linux/** (Linux).
if(WIN32)
  set(_lhsync_platform_os "platform/win/*.cpp")
  set(_lhsync_platform_libs ws2_32 iphlpapi setupapi hid shell32 ole32 advapi32 winhttp)
else()
  set(_lhsync_platform_os "platform/linux/*.cpp")
  find_package(Threads REQUIRED)
  set(_lhsync_platform_libs Threads::Threads rt ${CMAKE_DL_LIBS})
endif()
lhsync_add_target(lhsync_platform STATIC
  GLOBS "platform/*.cpp"
  RECURSE "${_lhsync_platform_os}"
  LIBS lhsync_util ${_lhsync_platform_libs})
