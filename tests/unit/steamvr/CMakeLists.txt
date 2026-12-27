if(NOT TARGET lhsync_steamvr_host)
  return()
endif()
lhsync_add_test(NAME steamvr
  SOURCES devices_test.cpp hands_test.cpp input_tap_test.cpp on_pose_test.cpp pose_tap_test.cpp
          transform_slot_test.cpp
  LIBS lhsync_steamvr_host)
if(LHSYNC_LOCAL_DIR)
  file(GLOB _lhsync_local_tests CONFIGURE_DEPENDS "${LHSYNC_LOCAL_DIR}/tests/*.cpp")
  if(_lhsync_local_tests)
    lhsync_add_test(NAME steamvr_local SOURCES ${_lhsync_local_tests} LIBS lhsync_steamvr_host)
  endif()
endif()
