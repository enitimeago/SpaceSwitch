# Shared CMake of the headset device parts; headsets/<id>/device/CMakeLists.txt includes it after project().

get_filename_component(LHSYNC_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(LHSYNC_COMMON_DIR "${CMAKE_CURRENT_LIST_DIR}")
file(STRINGS "${LHSYNC_ROOT}/VERSION" LHSYNC_VERSION LIMIT_COUNT 1)
string(STRIP "${LHSYNC_VERSION}" LHSYNC_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${LHSYNC_ROOT}/VERSION")
set(LHSYNC_DEVICE_TOOL "${LHSYNC_COMMON_DIR}/device_tool.py")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
add_compile_options(-Wall -Wno-unused-result "-ffile-prefix-map=${LHSYNC_ROOT}=.")

function(lhsync_device_daemon)
  cmake_parse_arguments(A "" "" "SOURCES;LIBS" ${ARGN})
  add_executable(lhsyncd
    "${LHSYNC_COMMON_DIR}/lhsyncd.c"
    "${LHSYNC_COMMON_DIR}/link_lines.c"
    "${LHSYNC_COMMON_DIR}/peers.c"
    "${LHSYNC_COMMON_DIR}/relay_lines.c"
    ${A_SOURCES})
  target_include_directories(lhsyncd PRIVATE "${LHSYNC_COMMON_DIR}")
  target_compile_definitions(lhsyncd PRIVATE "LHSYNC_PART_VERSION=\"${LHSYNC_VERSION}\"")
  if(A_LIBS)
    target_link_libraries(lhsyncd PRIVATE ${A_LIBS})
  endif()
  target_link_options(lhsyncd PRIVATE -s)
endfunction()

function(lhsync_device_package)
  cmake_parse_arguments(A "" "OUTPUT;PREFIX" "ENTRIES;DEPENDS" ${ARGN})
  set(out "${CMAKE_BINARY_DIR}/${A_OUTPUT}")
  set(prefix_args)
  if(A_PREFIX)
    set(prefix_args --prefix "${A_PREFIX}")
  endif()
  set(sources)
  foreach(e IN LISTS A_ENTRIES)
    string(FIND "${e}" "=" eq)
    math(EXPR start "${eq} + 1")
    string(SUBSTRING "${e}" ${start} -1 src)
    if(NOT src MATCHES "^\\$<")
      list(APPEND sources "${src}")
    endif()
  endforeach()
  add_custom_command(
    OUTPUT "${out}"
    COMMAND "${Python3_EXECUTABLE}" "${LHSYNC_DEVICE_TOOL}" pack --out "${out}" ${prefix_args} ${A_ENTRIES}
    DEPENDS ${sources} ${A_DEPENDS} "${LHSYNC_DEVICE_TOOL}"
    VERBATIM)
  add_custom_target(package ALL DEPENDS "${out}")
endfunction()
