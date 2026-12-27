# Steam Frame headset part: LHSync-frame.tar.gz, folder LHSync-frame/.
cmake_minimum_required(VERSION 3.20)
project(lhsync_device_frame C CXX)
include("${CMAKE_CURRENT_SOURCE_DIR}/../../common/device.cmake")

lhsync_device_daemon(SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/frame.c" "${CMAKE_CURRENT_SOURCE_DIR}/lhsight.c")

add_library(driver_lhsync_frame SHARED "${CMAKE_CURRENT_SOURCE_DIR}/driver/lhsync_frame.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/driver/relay.cpp")
set_target_properties(driver_lhsync_frame PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
target_include_directories(driver_lhsync_frame PRIVATE "${LHSYNC_ROOT}/third_party/openvr/headers")
target_compile_options(driver_lhsync_frame PRIVATE -fPIC -pthread)
target_link_options(driver_lhsync_frame PRIVATE -pthread -s)

set(P "${CMAKE_CURRENT_SOURCE_DIR}/package")
set(I "${CMAKE_CURRENT_SOURCE_DIR}/driver/resources/input")
lhsync_device_package(
  OUTPUT LHSync-frame.tar.gz
  PREFIX "LHSync-frame/"
  ENTRIES
    "b,755,lhsyncd=$<TARGET_FILE:lhsyncd>"
    "t,644,lhsync_frame/driver.vrdrivermanifest=${CMAKE_CURRENT_SOURCE_DIR}/driver/driver.vrdrivermanifest"
    "b,755,lhsync_frame/bin/linuxarm64/driver_lhsync_frame.so=$<TARGET_FILE:driver_lhsync_frame>"
    "t,644,lhsync_frame/resources/input/lhsync_controller_profile.json=${I}/lhsync_controller_profile.json"
    "t,644,lhsync_frame/resources/input/lhsync_controller_bindings.json=${I}/lhsync_controller_bindings.json"
    "t,755,install.sh=${P}/install.sh"
    "t,755,uninstall.sh=${P}/uninstall.sh"
    "t,755,update.sh=${P}/update.sh"
    "t,644,VERSION=${LHSYNC_ROOT}/VERSION"
    "t,644,lhsync.service=${P}/lhsync.service"
    "t,644,LICENSE=${LHSYNC_ROOT}/LICENSE"
    "t,644,OPENVR-LICENSE.txt=${LHSYNC_ROOT}/third_party/openvr/LICENSE"
  DEPENDS lhsyncd driver_lhsync_frame)
