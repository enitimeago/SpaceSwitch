# lhsync_add_version_info(<target> DESCRIPTION <text> [ICON <file.ico>] [APP_MANIFEST])
#
# Windows: adds a resource script to <target> with
#   - a version resource: CompanyName CreoleVR, ProductName LHSync, FileDescription <text>,
#     FileVersion and ProductVersion from VERSION, OriginalFilename <output file name>,
#     LegalCopyright "Copyright (c) 2026 CreoleVR";
#   - ICON: the icon file as icon resource 1;
#   - APP_MANIFEST (executables): an application manifest as resource 1 of type RT_MANIFEST
#     (per-monitor-v2 DPI awareness, asInvoker, Windows 10 and 11 supportedOS, UTF-8 code page,
#     common controls 6); the linker writes no manifest of its own.
# Other systems: no change.
function(lhsync_add_version_info target)
  cmake_parse_arguments(V "APP_MANIFEST" "DESCRIPTION;ICON" "" ${ARGN})
  if(NOT WIN32)
    return()
  endif()
  if(NOT V_DESCRIPTION)
    message(FATAL_ERROR "lhsync_add_version_info: DESCRIPTION is required")
  endif()

  get_target_property(_type ${target} TYPE)
  get_target_property(_name ${target} OUTPUT_NAME)
  if(NOT _name)
    set(_name ${target})
  endif()
  if(_type STREQUAL "EXECUTABLE")
    set(LHSYNC_VI_FILE_TYPE "VFT_APP")
    set(LHSYNC_VI_ORIGINAL "${_name}.exe")
  else()
    set(LHSYNC_VI_FILE_TYPE "VFT_DLL")
    set(LHSYNC_VI_ORIGINAL "${_name}.dll")
  endif()

  set(LHSYNC_VI_DESCRIPTION "${V_DESCRIPTION}")
  set(LHSYNC_VI_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}")
  set(LHSYNC_VI_VERSION_COMMAS "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")

  set(LHSYNC_VI_EXTRA "")
  if(V_ICON)
    file(TO_CMAKE_PATH "${V_ICON}" _icon)
    string(APPEND LHSYNC_VI_EXTRA "1 ICON \"${_icon}\"\n")
  endif()
  if(V_APP_MANIFEST AND _type STREQUAL "EXECUTABLE")
    set(_manifest "${CMAKE_CURRENT_BINARY_DIR}/${target}.manifest")
    configure_file("${CMAKE_SOURCE_DIR}/cmake/app.manifest.in" "${_manifest}" @ONLY)
    file(TO_CMAKE_PATH "${_manifest}" _manifest)
    string(APPEND LHSYNC_VI_EXTRA "1 24 \"${_manifest}\"\n")
    target_link_options(${target} PRIVATE "/MANIFEST:NO")
  endif()

  set(_rc "${CMAKE_CURRENT_BINARY_DIR}/${target}_version.rc")
  configure_file("${CMAKE_SOURCE_DIR}/cmake/version_info.rc.in" "${_rc}" @ONLY)
  target_sources(${target} PRIVATE "${_rc}")
  if(V_ICON)
    set_source_files_properties("${_rc}" PROPERTIES OBJECT_DEPENDS "${V_ICON}")
  endif()
endfunction()
