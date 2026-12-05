# kb::utils: depends on nothing (components/lib/utils/README.md). Header-only.
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The kb-core authors
kb_add_part(utils)

kb_header_checks(utils _kb_utils_checks HEADERS
  kb/utils/atomic_rmw.hpp kb/utils/crc.hpp kb/utils/endian.hpp kb/utils/fault_journal.hpp kb/utils/fixed_string.hpp
  kb/utils/numeric.hpp kb/utils/reset_reason.hpp kb/utils/result.hpp
  kb/utils/ring_buffer.hpp kb/utils/span.hpp kb/utils/static_vector.hpp kb/utils/status.hpp kb/utils/time.hpp
  kb/utils/outcome.hpp kb/utils/presence.hpp kb/utils/reading.hpp kb/utils/type_erasure.hpp kb/utils/utils.hpp)
# The atomics probe joins the cross build, where the symbol gate checks it (ADR-0039 point 4).
set_property(GLOBAL APPEND PROPERTY KB_CROSS_SOURCES ${_kb_utils_checks} "${CMAKE_CURRENT_SOURCE_DIR}/checks/atomic_probe.cpp")
set_property(GLOBAL APPEND PROPERTY KB_CROSS_LIBS kb::utils)

if(KB_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
  add_subdirectory(tests)
endif()
if(KB_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/CMakeLists.txt")
  add_subdirectory(fuzz)
endif()
