# Linux tests: the software canvas, the PC install, HTTP, the SDL window, the OpenVR client loader (test_linux), and the
# pose tap on a read-only page (test_linux_tap: its last case leaves the tap chained for the process).
if(NOT LHSYNC_LINUX)
  return()
endif()

set(_lhsync_linux_tests canvas_soft_test.cpp pc_install_test.cpp http_test.cpp)
set(_lhsync_linux_libs lhsync_setup lhsync_ui lhsync_platform)
if(TARGET lhsync_app)
  list(APPEND _lhsync_linux_tests window_sdl_test.cpp openvr_client_test.cpp
       "${CMAKE_SOURCE_DIR}/app/window_sdl.cpp" "${CMAKE_SOURCE_DIR}/app/overlay.cpp"
       "${CMAKE_SOURCE_DIR}/app/overlay_linux.cpp")
  find_package(SDL2 REQUIRED)
  if(TARGET SDL2::SDL2)
    list(APPEND _lhsync_linux_libs lhsync_appcore SDL2::SDL2 ${CMAKE_DL_LIBS})
  else()
    list(APPEND _lhsync_linux_libs lhsync_appcore ${SDL2_LIBRARIES} ${CMAKE_DL_LIBS})
  endif()
endif()
lhsync_add_test(NAME linux SOURCES ${_lhsync_linux_tests} LIBS ${_lhsync_linux_libs})
# The tests read tests/fixtures/ relative to the repository root.
set_tests_properties(linux PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(TARGET lhsync_app)
  if(NOT TARGET SDL2::SDL2)
    target_include_directories(test_linux PRIVATE ${SDL2_INCLUDE_DIRS})
  endif()
  add_library(fake_vrclient MODULE fake_vrclient.cpp)
  set_target_properties(fake_vrclient PROPERTIES PREFIX "")
  add_dependencies(test_linux lhsync_app fake_vrclient)
  target_compile_definitions(test_linux PRIVATE "LHSYNC_APP_PATH=\"$<TARGET_FILE:lhsync_app>\""
                                                "FAKE_VRCLIENT_PATH=\"$<TARGET_FILE:fake_vrclient>\"")
endif()

if(TARGET lhsync_steamvr_host)
  lhsync_add_test(NAME linux_tap SOURCES pose_tap_mprotect_test.cpp LIBS lhsync_steamvr_host)
endif()
