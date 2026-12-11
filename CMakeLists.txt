cmake_minimum_required(VERSION 3.20)
project(sfassault C CXX)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# Everything that is not specific to Star Fox Assault lives in gcn-recomp (a submodule):
# the recompiler, the GameCube runtime, the renderer and the frontends. See its README.
add_subdirectory(gcn-recomp)
gcn_enable_languages()

# The game keeps much of its code in relocatable modules on the disc, which it links at
# run time with OSLink. Each is recompiled at a canonical address (gcn-recomp docs/rels.md),
# using its symbols in analysis/rels/<module>.txt.
#
# m7, m8 and m009 all have module ID 11, which gcn-recomp's linker rejects. Until it can
# take several modules per ID (issue #22), only m8 is built: mb02 and mb10a import from it.
set(SFASSAULT_RELS
  md0 md1 md2 m0 m1 m10 m2 m3 m4 m5 m6 m8 m9
  mb01a mb01b mb02 mb05 mb10a mbg0 mbg1 mbg2)
list(TRANSFORM SFASSAULT_RELS APPEND .rel OUTPUT_VARIABLE SFASSAULT_REL_FILES)

gcn_add_game(
  NAME sfassault
  TITLE "Star Fox Assault"
  LABEL "sfassault-recomp"
  DISC_ID GF7E01
  # main.dol of GF7E01 revision 0 (disc SHA-1 065341b8575adea00fd0a75e389f135d32840423)
  DOL_SHA1 ae7201e7acd5a29acc807d7668a856392fd37ff9
  SYMBOLS ${CMAKE_SOURCE_DIR}/analysis/symbols.txt
  TABLES ${CMAKE_SOURCE_DIR}/recomp
  RELS ${SFASSAULT_REL_FILES}
  REL_SYMBOLS ${CMAKE_SOURCE_DIR}/analysis/rels
  # Game-specific runtime settings, installed from static initializers.
  SOURCES ${CMAKE_SOURCE_DIR}/src/widescreen.cpp ${CMAKE_SOURCE_DIR}/src/frame_rate.cpp
          ${CMAKE_SOURCE_DIR}/src/game_mode.cpp ${CMAKE_SOURCE_DIR}/src/controls.cpp
          ${CMAKE_SOURCE_DIR}/src/onfoot_modern.cpp
          ${CMAKE_SOURCE_DIR}/src/skip_intro.cpp
          ${CMAKE_SOURCE_DIR}/src/cutscenes.cpp
          ${CMAKE_SOURCE_DIR}/src/exit_to_desktop.cpp
          ${CMAKE_SOURCE_DIR}/src/draw_distance.cpp ${CMAKE_SOURCE_DIR}/src/second_pass.cpp ${CMAKE_SOURCE_DIR}/src/wide_cull.cpp
          ${CMAKE_SOURCE_DIR}/src/bug_report.cpp
  # The game's native rate; to be confirmed per mode (issue #7).
  FPS 60)

# Which source this is, for bug reports (src/bug_report.cpp): asked again at every build,
# and written only when it changes.
set(_stamp_dir ${CMAKE_BINARY_DIR}/stamp)
add_custom_target(sfassault_stamp
  BYPRODUCTS ${_stamp_dir}/build_stamp.h
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${_stamp_dir}/build_stamp.h
          -P ${CMAKE_SOURCE_DIR}/tools/build_stamp.cmake
  VERBATIM)
# runtime_check compiles src/ too: without a disc (a CI runner), that is all there is.
foreach(_target sfassault sfassault_bench runtime_check)
  if(TARGET ${_target})
    add_dependencies(${_target} sfassault_stamp)
    target_include_directories(${_target} PRIVATE ${_stamp_dir})
  endif()
endforeach()

# On Linux, the C++ runtime goes into the executable. A game built in a container (the Steam
# Deck path in README.md) then needs only the C library, SDL2 and OpenGL from the system it
# runs on, whatever libstdc++ that system has (tools/host_check.sh checks the rest).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  foreach(_target sfassault sfassault_bench)
    if(TARGET ${_target})
      target_link_options(${_target} PRIVATE -static-libstdc++ -static-libgcc)
    endif()
  endforeach()
endif()

# LLVM-MinGW's C++ runtime is a pair of DLLs. Put them next to the executables so the game
# starts from Explorer, not only from a shell with LLVM-MinGW on PATH.
if(MINGW)
  get_filename_component(_mingw_bin ${CMAKE_CXX_COMPILER} DIRECTORY)
  foreach(_target sfassault sfassault_bench)
    if(TARGET ${_target})
      add_custom_command(TARGET ${_target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${_mingw_bin}/libc++.dll ${_mingw_bin}/libunwind.dll $<TARGET_FILE_DIR:${_target}>)
    endif()
  endforeach()
endif()
