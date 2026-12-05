# The atomics gate (ADR-0039 point 4), run by the kb_parts_cross target:
#   cmake -DNM=<nm> -DLIST=<file with one object path per line> -P kb_atomic_gate.cmake
# Lists the undefined symbols of each object and fails when one is an __atomic_* or __sync_* library function: the
# call the compiler emits for a std::atomic operation the core has no instruction for (a read-modify-write on
# Armv6-M, any 64-bit atomic on a 32-bit core). arm-none-eabi ships no such function, so the gate fails at build
# time what would otherwise fail at the application's link, or worse, link against a non-atomic stand-in.
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The kb-core authors
cmake_minimum_required(VERSION 3.25)

if(NOT NM OR NOT EXISTS "${LIST}")
  message(FATAL_ERROR "kb_atomic_gate: needs -DNM=<nm> and -DLIST=<object list>")
endif()

file(STRINGS "${LIST}" objects)
set(found "")
set(count 0)
foreach(object IN LISTS objects)
  if(object STREQUAL "")
    continue()
  endif()
  execute_process(COMMAND "${NM}" -u "${object}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "kb_atomic_gate: ${NM} -u ${object} failed: ${err}")
  endif()
  math(EXPR count "${count} + 1")
  # One symbol per line, after the U column; Mach-O adds one leading underscore to C names.
  string(REPLACE "\n" ";" lines "${out}")
  set(calls "")
  foreach(line IN LISTS lines)
    if(line MATCHES "(^|[ \t])_?(__(atomic|sync)_[A-Za-z0-9_]+)$")
      list(APPEND calls "${CMAKE_MATCH_2}")
    endif()
  endforeach()
  if(calls)
    list(REMOVE_DUPLICATES calls)
    list(JOIN calls ", " names)
    string(APPEND found "  ${object}: ${names}\n")
  endif()
endforeach()

if(found)
  message(FATAL_ERROR "kb_atomic_gate: atomic library calls (ADR-0039: one writer uses load and store; two writers "
                      "use kb/utils/atomic_rmw.hpp; no 64-bit atomics):\n${found}")
endif()
message(STATUS "kb_atomic_gate: ${count} objects, no __atomic_* or __sync_* call")
