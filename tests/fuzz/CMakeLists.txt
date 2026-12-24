# Fuzz targets of the port's input paths: raw ADC result bytes and received CAN frames (both TWAI drivers). Each
# target is replayed over its seed corpus by CTest on every compiler; with KB_PORT_ESP32_BUILD_FUZZERS (Clang) the
# libFuzzer executables fuzz_<name> are built too (ci-tools ru-host-quality runs them).
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Kokeb Labs
function(kb_port_esp32_fuzz name library)
  string(REGEX REPLACE "^fuzz_" "" _stem "${name}") # fuzz_replay_<stem>: not a libFuzzer target (ci-tools)
  set(_sources "${CMAKE_CURRENT_SOURCE_DIR}/${name}.cpp")
  add_executable(fuzz_replay_${_stem} "${_harness}/kb_fuzz_replay_main.cpp" ${_sources})
  set(_targets fuzz_replay_${_stem})
  if(KB_PORT_ESP32_BUILD_FUZZERS)
    add_executable(${name} ${_sources})
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)
    list(APPEND _targets ${name})
  endif()
  foreach(_target IN LISTS _targets)
    target_compile_options(${_target} PRIVATE -fno-rtti -Wall -Wextra -Wpedantic -Wshadow -Werror)
    target_link_libraries(${_target} PRIVATE ${library} kb::interfaces_host)
  endforeach()
  add_test(NAME fuzz_replay_${_stem} COMMAND fuzz_replay_${_stem} "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${name}")
endfunction()

kb_port_esp32_fuzz(fuzz_adc_decode kb_port_esp32_full)
kb_port_esp32_fuzz(fuzz_can_rx kb_port_esp32_full)
kb_port_esp32_fuzz(fuzz_can_rx_v6 kb_port_esp32_full_v6)
