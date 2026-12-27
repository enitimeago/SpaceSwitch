# test_core_rig: core_rig_test.cpp and every headsets/<id>/tests/rig_test.cpp.
file(GLOB _core_rig_payloads CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/headsets/*/tests/payload*.json")
file(GLOB _core_rig_module_tests CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/headsets/*/tests/rig_test.cpp")
list(SORT _core_rig_payloads)
list(SORT _core_rig_module_tests)
set(_core_rig_rows "")
foreach(_payload IN LISTS _core_rig_payloads)
  get_filename_component(_tests "${_payload}" DIRECTORY)
  get_filename_component(_dir "${_tests}" DIRECTORY)
  get_filename_component(_id "${_dir}" NAME)
  string(APPEND _core_rig_rows "{\"${_id}\", \"${_payload}\"},\n")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/core_rig_payloads.inc.tmp" "${_core_rig_rows}")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/core_rig_payloads.inc.tmp"
               "${CMAKE_CURRENT_BINARY_DIR}/core_rig_payloads.inc" COPYONLY)

lhsync_add_test(NAME core_rig SOURCES core_rig_test.cpp ${_core_rig_module_tests} LIBS lhsync_core)
target_compile_definitions(test_core_rig PRIVATE "LHSYNC_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
target_include_directories(test_core_rig PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
