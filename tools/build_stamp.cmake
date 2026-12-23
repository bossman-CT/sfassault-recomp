# Writes build_stamp.h: which source this build is, for bug reports (src/bug_report.cpp).
#
#   cmake -DSRC=<project folder> -DOUT=<header> -P tools/build_stamp.cmake
#
# The release ZIP has no .git folder, only the VERSION.txt that make_release_zip.py writes.
# A clone asks git. The header is rewritten only when the text changes.
set(_build "")
if(EXISTS "${SRC}/VERSION.txt")
  file(STRINGS "${SRC}/VERSION.txt" _lines LIMIT_COUNT 1)
  if(_lines MATCHES "^sfassault-recomp ([^ ]+) \\(([0-9a-f]+)\\)")
    set(_version "${CMAKE_MATCH_1}")
    string(SUBSTRING "${CMAKE_MATCH_2}" 0 7 _commit)
    if(_version MATCHES "^online-test-")
      set(_build "${_version} (commit ${_commit}, online test ZIP)")
    else()
      set(_build "${_version} (commit ${_commit}, release ZIP)")
    endif()
  endif()
endif()

# Only this folder's own repository: a ZIP unpacked inside another one is not that one.
find_package(Git QUIET)
if(NOT _build AND GIT_FOUND AND EXISTS "${SRC}/.git")
  function(_git out)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SRC}" ${ARGN}
                    OUTPUT_VARIABLE _text OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET RESULT_VARIABLE _failed)
    if(_failed)
      set(_text "")
    endif()
    set(${out} "${_text}" PARENT_SCOPE)
  endfunction()
  _git(_commit rev-parse --short=7 HEAD)
  if(_commit)
    _git(_tag describe --tags --match "v[0-9]*" --exact-match HEAD)
    if(_tag)
      set(_build "${_tag} (commit ${_commit})")
    else()
      # The release it follows, if the clone has its tag: v0.1.0-3-g1234567.
      _git(_after describe --tags --match "v[0-9]*" --abbrev=7 HEAD)
      set(_build "commit ${_commit}")
      if(_after)
        string(APPEND _build " (${_after})")
      endif()
    endif()
    _git(_changed status --porcelain --untracked-files=no)
    if(_changed)
      string(APPEND _build " with local changes")
    endif()
  endif()
endif()

if(NOT _build)
  set(_build "unknown")
endif()
string(REGEX REPLACE "[\"\\\\]" "" _build "${_build}")
file(CONFIGURE OUTPUT "${OUT}" CONTENT "#define SFA_BUILD \"@_build@\"\n" @ONLY)
