# lhsync_util: core/util/*.cpp. Depends on nothing in the tree.
file(GLOB LHSYNC_UTIL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/util/*.cpp")
list(SORT LHSYNC_UTIL_SOURCES)
add_library(lhsync_util STATIC ${LHSYNC_UTIL_SOURCES})

# lhsync_gravity: core/gravity/*.cpp. Depends on lhsync_util.
file(GLOB LHSYNC_GRAVITY_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gravity/*.cpp")
list(SORT LHSYNC_GRAVITY_SOURCES)
add_library(lhsync_gravity STATIC ${LHSYNC_GRAVITY_SOURCES})
target_link_libraries(lhsync_gravity PUBLIC lhsync_util)

# lhsync_core: every other core/**/*.cpp.
file(GLOB_RECURSE LHSYNC_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(REMOVE_ITEM LHSYNC_CORE_SOURCES ${LHSYNC_UTIL_SOURCES} ${LHSYNC_GRAVITY_SOURCES})
list(SORT LHSYNC_CORE_SOURCES)
add_library(lhsync_core STATIC ${LHSYNC_CORE_SOURCES})
target_link_libraries(lhsync_core PUBLIC lhsync_gravity lhsync_util)
