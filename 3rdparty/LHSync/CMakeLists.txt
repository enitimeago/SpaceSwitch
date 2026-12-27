cmake_minimum_required(VERSION 3.24)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" LHSYNC_VERSION LIMIT_COUNT 1)
string(STRIP "${LHSYNC_VERSION}" LHSYNC_VERSION)

project(LHSync VERSION ${LHSYNC_VERSION} LANGUAGES C CXX)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(LHSYNC_LINUX ON)
else()
  set(LHSYNC_LINUX OFF)
endif()

option(LHSYNC_BUILD_APP "Build the app (LHSync)" ON)
option(LHSYNC_BUILD_TOOLS "Build the tools (tools/*)" ON)
option(LHSYNC_BUILD_TESTS "Build the unit tests (tests/unit/*)" ON)
option(LHSYNC_BUILD_STEAMVR_HOST "Build the SteamVR host (driver_lhsync)" ON)
option(LHSYNC_BUILD_MONADO_HOST "Build the Monado host (lhsync-monado, Linux)" ${LHSYNC_LINUX})
set(LHSYNC_LOCAL_DIR "" CACHE PATH "Folder with src/*.cpp that define MakeLocalSources (hosts/steamvr/local_sources.h)")
if(NOT LHSYNC_LINUX)
  set(LHSYNC_BUILD_MONADO_HOST OFF CACHE BOOL "Build the Monado host (lhsync-monado, Linux)" FORCE)
endif()

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(LHSYNC_LINUX)
  # The static libraries are linked into driver_lhsync.so.
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(LHSyncCompiler)
include(LHSyncTargets)
include(LHSyncVersionInfo OPTIONAL)

set(LHSYNC_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.h.in"
               "${LHSYNC_GENERATED_DIR}/core/util/version.h" @ONLY)

include_directories("${CMAKE_CURRENT_SOURCE_DIR}" "${LHSYNC_GENERATED_DIR}")

if(LHSYNC_BUILD_TESTS)
  enable_testing()
endif()

add_subdirectory(core)
add_subdirectory(platform)
add_subdirectory(service)
add_subdirectory(hosts/steamvr)
add_subdirectory(hosts/lighthouse_shim)
add_subdirectory(hosts/monado)
add_subdirectory(headsets)
add_subdirectory(ui)
add_subdirectory(app)
add_subdirectory(tools)
add_subdirectory(tests)
