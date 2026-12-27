# lhsync_sim: simulator scenarios through the engine.
add_library(lhsync_sim_lib STATIC scenario.cpp sim.cpp)
target_link_libraries(lhsync_sim_lib PUBLIC lhsync_core)

add_executable(lhsync_sim main.cpp)
target_link_libraries(lhsync_sim PRIVATE lhsync_sim_lib)
