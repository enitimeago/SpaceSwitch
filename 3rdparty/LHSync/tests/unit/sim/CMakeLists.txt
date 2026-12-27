# test_sim: the simulator's projection, cadence, rotor timing, determinism and scenario validation.
if(TARGET lhsync_sim_lib)
  lhsync_add_test(NAME sim SOURCES sim_test.cpp LIBS lhsync_sim_lib)
  target_compile_definitions(test_sim PRIVATE "LHSYNC_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
endif()
