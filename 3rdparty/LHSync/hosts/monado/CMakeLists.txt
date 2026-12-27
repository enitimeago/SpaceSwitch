# Monado host (Linux).
if(NOT LHSYNC_BUILD_MONADO_HOST)
  return()
endif()

file(GLOB _lhsync_monado_sources CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/hosts/monado/*.cpp")
list(FILTER _lhsync_monado_sources EXCLUDE REGEX "/hosts/monado/main\\.cpp$")
list(SORT _lhsync_monado_sources)
add_library(lhsync_monado_host STATIC ${_lhsync_monado_sources})
target_include_directories(lhsync_monado_host PUBLIC
  "${CMAKE_SOURCE_DIR}/third_party/openxr/include"
  "${CMAKE_SOURCE_DIR}/third_party/monado/include")
target_link_libraries(lhsync_monado_host PUBLIC lhsync_service lhsync_platform lhsync_util ${CMAKE_DL_LIBS})

add_executable(lhsync_monado "${CMAKE_SOURCE_DIR}/hosts/monado/main.cpp")
target_link_libraries(lhsync_monado PRIVATE lhsync_monado_host lhsync_service)
set_target_properties(lhsync_monado PROPERTIES OUTPUT_NAME "lhsync-monado")
