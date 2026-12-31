cmake_minimum_required(VERSION 3.20)
project(sfassault C CXX)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# Everything that is not specific to Star Fox Assault lives in gcn-recomp (a submodule):
# the recompiler, the GameCube runtime, the renderer and the frontends. See its README.
# Online versus in normal versions (#304). THIS LINE is the switch: ON or OFF. The project owner
# decides. tools/build.ps1 and tools/test_release.ps1 read it here. OFF: netplay on this PC only.
set(SFASSAULT_ONLINE_DEFAULT ON)
# An online test version (tools/make_release_zip.py --online-test) always has it. In the folder of a
# release ZIP, VERSION.txt and the line above decide, whatever an earlier build left in the cache.
# In a clone, -DGCN_NETPLAY_ONLINE=ON or OFF overrides the line above (docs/dev/netplay.md).
set(GCN_NETPLAY_ONLINE ${SFASSAULT_ONLINE_DEFAULT} CACHE BOOL "Allow netplay over the network, not only on this PC")
if(EXISTS "${CMAKE_SOURCE_DIR}/VERSION.txt" AND NOT EXISTS "${CMAKE_SOURCE_DIR}/.git")
  file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION.txt" _version LIMIT_COUNT 1)
  if(_version MATCHES "^sfassault-recomp online-test-[0-9]+ ")
    set_property(CACHE GCN_NETPLAY_ONLINE PROPERTY VALUE ON)
  else()
    set_property(CACHE GCN_NETPLAY_ONLINE PROPERTY VALUE ${SFASSAULT_ONLINE_DEFAULT})
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION.txt")
endif()
message(STATUS "Online play (GCN_NETPLAY_ONLINE) is ${GCN_NETPLAY_ONLINE} in this build folder")
add_subdirectory(gcn-recomp)
gcn_enable_languages()

# The game keeps much of its code in relocatable modules on the disc, which it links at
# run time with OSLink. Each is recompiled at a canonical address (gcn-recomp docs/rels.md),
# using its symbols in analysis/rels/<module>.txt.
#
# m7, m8 and m009 all have module ID 11. gcn-recomp's linker tells them apart by what
# imports them and by their section sizes. mb02 and mb10a link against m8 (issue #22).
set(SFASSAULT_RELS
  md0 md1 md2 m0 m1 m10 m2 m3 m4 m5 m6 m8 m9
  mb01a mb01b mb02 mb05 mb10a mbg0 mbg1 mbg2
  m7 m009)
list(TRANSFORM SFASSAULT_RELS APPEND .rel OUTPUT_VARIABLE SFASSAULT_REL_FILES)

gcn_add_game(
  NAME sfassault
  TITLE "Star Fox Assault"
  LABEL "sfassault-recomp"
  CODE_PREFIX FOX   # netplay join codes: FOX-XXXX-XXXX
  DISC_ID GF7E01
  # main.dol of GF7E01 revision 0 (disc SHA-1 065341b8575adea00fd0a75e389f135d32840423)
  DOL_SHA1 ae7201e7acd5a29acc807d7668a856392fd37ff9
  SYMBOLS ${CMAKE_SOURCE_DIR}/analysis/symbols.txt
  TABLES ${CMAKE_SOURCE_DIR}/recomp
  RELS ${SFASSAULT_REL_FILES}
  REL_SYMBOLS ${CMAKE_SOURCE_DIR}/analysis/rels
  # Game-specific runtime settings, installed from static initializers.
  SOURCES ${CMAKE_SOURCE_DIR}/src/widescreen.cpp
          # Before frame_rate.cpp: the menu then shows its option below Frame rate.
          ${CMAKE_SOURCE_DIR}/src/hold_speed.cpp ${CMAKE_SOURCE_DIR}/src/frame_rate.cpp
          ${CMAKE_SOURCE_DIR}/src/game_mode.cpp ${CMAKE_SOURCE_DIR}/src/controls.cpp
          ${CMAKE_SOURCE_DIR}/src/onfoot_modern.cpp ${CMAKE_SOURCE_DIR}/src/vehicle_aim.cpp
          ${CMAKE_SOURCE_DIR}/src/modern_default.cpp
          ${CMAKE_SOURCE_DIR}/src/modern_buttons.cpp ${CMAKE_SOURCE_DIR}/src/arwing_bank.cpp ${CMAKE_SOURCE_DIR}/src/arwing_turn.cpp
          ${CMAKE_SOURCE_DIR}/src/mouse_aim.cpp ${CMAKE_SOURCE_DIR}/src/keyboard_mouse.cpp
          ${CMAKE_SOURCE_DIR}/src/button_prompts.cpp ${CMAKE_SOURCE_DIR}/src/button_art.cpp
          ${CMAKE_SOURCE_DIR}/src/landmaster_aim.cpp
          ${CMAKE_SOURCE_DIR}/src/skip_intro.cpp
          ${CMAKE_SOURCE_DIR}/src/cutscenes.cpp
          ${CMAKE_SOURCE_DIR}/src/faster_menus.cpp
          ${CMAKE_SOURCE_DIR}/src/exit_to_desktop.cpp
          ${CMAKE_SOURCE_DIR}/src/sound_groups.cpp
          ${CMAKE_SOURCE_DIR}/src/draw_distance.cpp ${CMAKE_SOURCE_DIR}/src/second_pass.cpp ${CMAKE_SOURCE_DIR}/src/wide_cull.cpp
          ${CMAKE_SOURCE_DIR}/src/draw_sync.cpp ${CMAKE_SOURCE_DIR}/src/effect_index.cpp
          ${CMAKE_SOURCE_DIR}/src/bug_report.cpp
          ${CMAKE_SOURCE_DIR}/src/online.cpp
          ${CMAKE_SOURCE_DIR}/src/app_icon.cpp
          ${CMAKE_SOURCE_DIR}/src/update_check.cpp
          ${CMAKE_SOURCE_DIR}/src/free_aim.cpp ${CMAKE_SOURCE_DIR}/src/netplay_checks.cpp
          ${CMAKE_SOURCE_DIR}/src/netplay_unlocks.cpp
          ${CMAKE_SOURCE_DIR}/src/versus_bots.cpp ${CMAKE_SOURCE_DIR}/src/bot_nav.cpp ${CMAKE_SOURCE_DIR}/src/bot_vehicle.cpp
          ${CMAKE_SOURCE_DIR}/src/cpu_screens.cpp ${CMAKE_SOURCE_DIR}/src/story_character.cpp
          ${CMAKE_SOURCE_DIR}/src/cheats/unlock.cpp ${CMAKE_SOURCE_DIR}/src/cheats/player.cpp
          ${CMAKE_SOURCE_DIR}/src/save_summary.cpp
          ${CMAKE_SOURCE_DIR}/src/speedrun.cpp
          ${CMAKE_SOURCE_DIR}/src/mod_packs.cpp ${CMAKE_SOURCE_DIR}/src/mod_text.cpp
  # Guest registers in C locals: less CPU time in the game's own code (issue #221).
  GUEST_REGISTERS_LOCAL
  # The game's native rate; to be confirmed per mode (issue #7).
  FPS 60)

# tests/mod_packs_test.cpp: mods that change entries of the packed files, or the text, on a disc made up there.
# `ninja sfassault_packs_test`, then run it. It needs no disc image.
add_executable(sfassault_packs_test EXCLUDE_FROM_ALL tests/mod_packs_test.cpp src/mod_packs.cpp src/mod_text.cpp
  gcn-recomp/runtime/mods_pack.cpp gcn-recomp/runtime/mods_file.cpp)
set_target_properties(sfassault_packs_test PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(sfassault_packs_test PRIVATE gcn-recomp/runtime)

# Which source this is, for bug reports (src/bug_report.cpp): asked again at every build,
# and written only when it changes.
set(_stamp_dir ${CMAKE_BINARY_DIR}/stamp)
add_custom_target(sfassault_stamp
  BYPRODUCTS ${_stamp_dir}/build_stamp.h
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${_stamp_dir}/build_stamp.h
          -P ${CMAKE_SOURCE_DIR}/tools/build_stamp.cmake
  VERBATIM)
foreach(_target sfassault sfassault_bench)
  if(TARGET ${_target})
    add_dependencies(${_target} sfassault_stamp)
    target_include_directories(${_target} PRIVATE ${_stamp_dir})
  endif()
endforeach()

# A build of the game builds the benchmark too. The benchmark has stubs for the renderer and
# the controllers, so a new call from src/ can break its link while the game's still works,
# and CI, without a disc, builds neither (#187).
if(TARGET sfassault AND TARGET sfassault_bench)
  add_dependencies(sfassault sfassault_bench)
endif()

# The app icon (original art, assets/icon/README.md) and version information in the exe.
# src/app_icon.cpp gives the same icon to the game window, for the title bar and the taskbar.
if(WIN32 AND TARGET sfassault)
  set(_rc ${CMAKE_SOURCE_DIR}/src/sfassault.rc)
  set_property(SOURCE ${_rc} APPEND PROPERTY INCLUDE_DIRECTORIES ${CMAKE_SOURCE_DIR}/assets/icon)
  set_property(SOURCE ${_rc} APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/assets/icon/app.ico)
  target_sources(sfassault PRIVATE ${_rc})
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
