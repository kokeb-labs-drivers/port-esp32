# kb_layout_fingerprint: a build-time fingerprint of the headers that define a region two images share (ADR-0041 point 1).
#
#   kb_layout_fingerprint(TARGET <target> ROOT <header> [OUTPUT <file>] [INCLUDE_DIRS <dir>...])
#
# ROOT is the header that defines the HAL's shared-region struct. Every quoted #include "..." reachable from it is
# followed (the including file's own directory first, then the include directories of <target> and of the targets it
# links, then INCLUDE_DIRS); the sorted relative paths and the contents of that closure are hashed with SHA-256, and
# the first 32 bits become
#
#   namespace kb::generated { inline constexpr uint32_t kLayoutFingerprint = 0x9C41E2A7U; }
#
# in <build>/kb_layout_fingerprint_<target>/kb_layout_fingerprint.hpp (OUTPUT overrides the file), which both images
# compile into RegionHeader.version. The directory is added to <target>'s include path. Call it after the target's
# include directories and links are set.
#
# Rules: an unresolved quoted include is a configure error; angle-bracket includes (the standard library) are not
# followed; an include cycle ends; a file's key is its path relative to the include directory that holds it (else
# relative to ROOT's directory), so the same tree built at another path gives the same value. The scan is textual,
# so a commented-out quoted include is followed too. A comment edit in the closure changes the value: both images
# are built from one tree, so this only forces the rebuild they get anyway. CRLF and LF checkouts differ.
# kb_layout_fingerprint_compute(ROOT <header> INCLUDE_DIRS <dir>... OUT_VALUE <var> [OUT_FILES <var>]) is the pure
# part (also usable with cmake -P); tests/cmake tests it.
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The kb-core authors
include_guard(GLOBAL)

# IN_LIST is used below; a cmake -P script run starts with the policy unset on older CMake (CI's), so set it here.
cmake_policy(SET CMP0057 NEW)

# The files of the closure and the fingerprint, without a target.
function(kb_layout_fingerprint_compute)
  cmake_parse_arguments(PARSE_ARGV 0 ARG "" "ROOT;OUT_VALUE;OUT_FILES" "INCLUDE_DIRS")
  if(NOT ARG_ROOT OR NOT ARG_OUT_VALUE)
    message(FATAL_ERROR "kb_layout_fingerprint: needs ROOT and OUT_VALUE")
  endif()
  set(dirs "")
  foreach(d IN LISTS ARG_INCLUDE_DIRS)
    if(IS_DIRECTORY "${d}")
      file(REAL_PATH "${d}" real)
      list(APPEND dirs "${real}")
    endif()
  endforeach()

  # The root: as given, else against the include directories.
  set(root "")
  if(EXISTS "${ARG_ROOT}" AND NOT IS_DIRECTORY "${ARG_ROOT}")
    file(REAL_PATH "${ARG_ROOT}" root)
  else()
    foreach(d IN LISTS dirs)
      if(EXISTS "${d}/${ARG_ROOT}" AND NOT IS_DIRECTORY "${d}/${ARG_ROOT}")
        file(REAL_PATH "${d}/${ARG_ROOT}" root)
        break()
      endif()
    endforeach()
  endif()
  if(root STREQUAL "")
    message(FATAL_ERROR "kb_layout_fingerprint: ROOT '${ARG_ROOT}' is not a file and is in no include directory")
  endif()
  get_filename_component(root_dir "${root}" DIRECTORY)

  set(queue "${root}")
  set(seen "${root}")
  set(entries "")
  set(files "")
  while(queue)
    list(POP_FRONT queue file)
    list(APPEND files "${file}")
    get_filename_component(file_dir "${file}" DIRECTORY)

    # Key: relative to the longest include directory that holds the file, else to ROOT's directory.
    set(base "${root_dir}")
    set(base_length 0)
    foreach(d IN LISTS dirs)
      string(LENGTH "${d}" d_length)
      string(FIND "${file}" "${d}/" at)
      if(at EQUAL 0 AND d_length GREATER base_length)
        set(base "${d}")
        set(base_length ${d_length})
      endif()
    endforeach()
    file(RELATIVE_PATH key "${base}" "${file}")
    file(SHA256 "${file}" digest)
    list(APPEND entries "${key}:${digest}")

    file(READ "${file}" text)
    string(REGEX MATCHALL "(^|\n)[ \t]*#[ \t]*include[ \t]*\"[^\"\n]+\"" found "${text}")
    foreach(match IN LISTS found)
      string(REGEX REPLACE "^.*\"([^\"]+)\"$" "\\1" name "${match}")
      set(resolved "")
      foreach(d IN ITEMS "${file_dir}" ${dirs})
        if(EXISTS "${d}/${name}" AND NOT IS_DIRECTORY "${d}/${name}")
          file(REAL_PATH "${d}/${name}" resolved)
          break()
        endif()
      endforeach()
      if(resolved STREQUAL "")
        message(FATAL_ERROR "kb_layout_fingerprint: unresolved include \"${name}\" in ${file}")
      endif()
      if(NOT resolved IN_LIST seen)
        list(APPEND seen "${resolved}")
        list(APPEND queue "${resolved}")
      endif()
    endforeach()
  endwhile()

  list(SORT entries)
  list(JOIN entries "\n" joined)
  string(SHA256 total "${joined}")
  string(SUBSTRING "${total}" 0 8 head)
  string(TOUPPER "${head}" head)
  set(${ARG_OUT_VALUE} "0x${head}U" PARENT_SCOPE)
  if(ARG_OUT_FILES)
    list(SORT files)
    set(${ARG_OUT_FILES} "${files}" PARENT_SCOPE)
  endif()
endfunction()

# The include directories a target compiles with: its own, then those of the targets it links, in order.
function(_kb_layout_fingerprint_dirs target out)
  set(result "")
  set(todo "${target}")
  set(done "")
  while(todo)
    list(POP_FRONT todo t)
    if(t IN_LIST done OR NOT TARGET ${t})
      continue()
    endif()
    list(APPEND done "${t}")
    get_target_property(type ${t} TYPE)
    set(props INTERFACE_INCLUDE_DIRECTORIES)
    if(NOT type STREQUAL "INTERFACE_LIBRARY")
      list(PREPEND props INCLUDE_DIRECTORIES)
    endif()
    foreach(prop IN LISTS props)
      get_target_property(values ${t} ${prop})
      foreach(v IN LISTS values)
        if(v MATCHES "^\\$<BUILD_INTERFACE:([^>]*)>$")
          set(v "${CMAKE_MATCH_1}")
        endif()
        if(v AND NOT v MATCHES "\\$<" AND NOT v IN_LIST result)
          list(APPEND result "${v}")
        endif()
      endforeach()
    endforeach()
    get_target_property(links ${t} INTERFACE_LINK_LIBRARIES)
    foreach(l IN LISTS links)
      if(TARGET ${l})
        list(APPEND todo "${l}")
      endif()
    endforeach()
  endwhile()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(kb_layout_fingerprint)
  cmake_parse_arguments(PARSE_ARGV 0 ARG "" "TARGET;ROOT;OUTPUT" "INCLUDE_DIRS")
  if(NOT ARG_TARGET OR NOT ARG_ROOT)
    message(FATAL_ERROR "kb_layout_fingerprint: needs TARGET and ROOT")
  endif()
  if(NOT TARGET ${ARG_TARGET})
    message(FATAL_ERROR "kb_layout_fingerprint: '${ARG_TARGET}' is not a target")
  endif()
  _kb_layout_fingerprint_dirs(${ARG_TARGET} dirs)
  list(APPEND dirs ${ARG_INCLUDE_DIRS})
  kb_layout_fingerprint_compute(ROOT "${ARG_ROOT}" INCLUDE_DIRS ${dirs} OUT_VALUE value OUT_FILES files)

  if(ARG_OUTPUT)
    set(output "${ARG_OUTPUT}")
  else()
    set(output "${CMAKE_CURRENT_BINARY_DIR}/kb_layout_fingerprint_${ARG_TARGET}/kb_layout_fingerprint.hpp")
  endif()
  string(CONCAT content "// Generated by kb_layout_fingerprint(TARGET ${ARG_TARGET} ROOT ${ARG_ROOT}). Do not edit.\n"
    "#ifndef KB_GENERATED_LAYOUT_FINGERPRINT_HPP\n#define KB_GENERATED_LAYOUT_FINGERPRINT_HPP\n\n#include <cstdint>\n\n"
    "namespace kb::generated {\n\n"
    "/// SHA-256 (first 32 bits) of the quoted-include closure of ${ARG_ROOT}.\n"
    "inline constexpr uint32_t kLayoutFingerprint = ${value};\n\n"
    "} // namespace kb::generated\n\n#endif // KB_GENERATED_LAYOUT_FINGERPRINT_HPP\n")
  set(old "")
  if(EXISTS "${output}")
    file(READ "${output}" old)
  endif()
  if(NOT old STREQUAL content)  # unchanged value: no rebuild
    file(WRITE "${output}" "${content}")
  endif()
  get_filename_component(output_dir "${output}" DIRECTORY)
  get_target_property(type ${ARG_TARGET} TYPE)
  if(type STREQUAL "INTERFACE_LIBRARY")
    target_include_directories(${ARG_TARGET} INTERFACE "${output_dir}")
  else()
    target_include_directories(${ARG_TARGET} PUBLIC "${output_dir}")
  endif()
  set_target_properties(${ARG_TARGET} PROPERTIES KB_LAYOUT_FINGERPRINT "${value}")
  # A change in the closure re-runs configure, which regenerates the constant.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${files})
endfunction()
