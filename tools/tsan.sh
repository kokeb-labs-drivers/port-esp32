#!/usr/bin/env bash
# The host tests under ThreadSanitizer: test_i2c.cpp and test_can.cpp run real threads against the port's locks,
# with every other host test beside them. Run by CI (ci-tsan.yml); ru-host-quality runs ASan and UBSan only, which
# do not see data races.
#
#   tools/tsan.sh [BUILD_DIR]    BUILD_DIR must not exist yet (default: a new temporary folder); nothing is removed.
#   CXX (default clang++-18), TSAN_REPEAT (default 3): each test must pass this many times in a row, because a race
#   shows only on some schedules.
#
# Not covered: a FreeRTOS kernel, any target, and an interleaving no test produces. The layout and compile-fail tests
# run no instrumented program and are left out.
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Kokeb Labs
set -euo pipefail
cd "$(dirname "$0")/.."
if [ -n "${1:-}" ]; then
  [ ! -e "$1" ] || { echo "$1 exists: give a path that does not"; exit 2; }
  mkdir -p "$1"
  build="$1"
else
  build="$(mktemp -d "${TMPDIR:-/tmp}/port-tsan.XXXXXX")"
fi
cxx="${CXX:-clang++-18}"
jobs="$(getconf _NPROCESSORS_ONLN)"
export TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1"

# Canary: a deliberate data race must be reported, or a clean run below would prove nothing.
cat >"$build/race.cpp" <<'CPP'
#include <thread>
int main() {
  int shared = 0;
  std::thread other([&shared] { for (int i = 0; i < 1000; ++i) { ++shared; } });
  for (int i = 0; i < 1000; ++i) { ++shared; }
  other.join();
  return 0;
}
CPP
"$cxx" -std=c++20 -pthread -fsanitize=thread -g "$build/race.cpp" -o "$build/race"
if "$build/race" >"$build/race.log" 2>&1 || ! grep -q "WARNING: ThreadSanitizer: data race" "$build/race.log"; then
  cat "$build/race.log"; echo "FAIL: ThreadSanitizer did not report the canary race"; exit 1
fi
echo "canary: the deliberate race was reported"

cmake -S . -B "$build/port" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER="$cxx" \
  "-DCMAKE_CXX_FLAGS=-fsanitize=thread -fno-omit-frame-pointer -O1 -g" \
  -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread -DKB_PORT_ESP32_BUILD_TESTS=ON
cmake --build "$build/port" --parallel "$jobs"
ctest --test-dir "$build/port" --output-on-failure --timeout 600 --parallel "$jobs" \
  --repeat "until-fail:${TSAN_REPEAT:-3}" -E '_compile_fail_|_layout'
