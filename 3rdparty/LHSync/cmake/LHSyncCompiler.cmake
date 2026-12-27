# Compiler and linker settings for every target of the tree.

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
  set(CMAKE_C_FLAGS_RELEASE "/O2 /DNDEBUG")
  set(CMAKE_CXX_FLAGS_RELEASE "/O2 /DNDEBUG")
  file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}" _lhsync_native_root)
  add_compile_options(/fp:precise /utf-8 /W4 /Brepro "/d1trimfile:${_lhsync_native_root}")
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
  # /PDBALTPATH:<pdb file name>, the value the linker gives %_PDB%.
  add_link_options(/Brepro "/PDBALTPATH:$<TARGET_PDB_FILE_NAME:$<TARGET_PROPERTY:NAME>>")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
  set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
  add_compile_options(-ffp-contract=off -fvisibility=hidden "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=." -Wall -Wextra)
endif()
