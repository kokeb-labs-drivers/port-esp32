#!/usr/bin/env bash
# Reproducible build and size/stack budgets of the port on real targets. Run inside the pinned ESP-IDF image (CI:
# ci-target-checks.yml).
#
#   tools/idf_checks.sh [WORK]     WORK must not exist yet (default: a new temporary folder); nothing is removed.
#
# Reproducible: port_selftest for ESP32-C6 is built from two copies of the sources in folders of different names, with
# CONFIG_APP_REPRODUCIBLE_BUILD; the application, bootloader and partition table binaries and the port's objects
# (debug information stripped) must be byte for byte equal. Not covered: another machine or ESP-IDF version, the other
# targets, the ELF file and debug information.
# Budgets: the port's objects of that build and of one for ESP32-S3 (tools/size_budgets.py, tools/size_budgets.json).
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Kokeb Labs
set -euo pipefail
src="$(cd "$(dirname "$0")/.." && pwd)"
if [ -n "${1:-}" ]; then
  [ ! -e "$1" ] || { echo "$1 exists: give a path that does not"; exit 2; }
  mkdir -p "$1"; work="$(cd "$1" && pwd)"
else
  work="$(mktemp -d)"
fi
echo "CONFIG_APP_REPRODUCIBLE_BUILD=y" >"$work/repro.defaults"

build() { # build <source copy> <build folder> <target>
  mkdir -p "$1"
  tar -C "$src" --exclude=.git --exclude='./build*' -cf - . | tar -xf - -C "$1"
  idf.py -C "$1/examples/esp32" -B "$2" -DIDF_TARGET="$3" -DKB_PORT_ESP32_STACK_USAGE=ON -DKB_PORT_ESP32_MAP_PATHS=ON \
    -DSDKCONFIG_DEFAULTS="$1/examples/esp32/sdkconfig.defaults;$work/repro.defaults" build >"$2.log" 2>&1 ||
    { tail -40 "$2.log"; return 1; }
}

outputs() { # outputs <build folder> <tool prefix> <out folder>: the files compared
  mkdir -p "$3/objects"
  cp "$1"/kb_port_esp32_port_selftest.bin "$1/bootloader/bootloader.bin" "$1/partition_table/partition-table.bin" "$3/"
  (cd "$1/esp-idf/kb_port_esp32" && find . -name '*.obj' -print0 | sort -z) |
    while IFS= read -r -d '' f; do
      # CMake names an object's folder after the source's absolute path: keep the part below the source copy, since
      # src/ and src/boundary/ hold files of the same name.
      name="${f##*/repo/}"
      mkdir -p "$3/objects/$(dirname "$name")"
      "$2objcopy" --strip-debug "$1/esp-idf/kb_port_esp32/$f" "$3/objects/$name"
    done
}

echo "build 1 (esp32c6) ..."; build "$work/a/repo" "$work/a/build" esp32c6
sleep 1 # so that a time stamp in an output would differ
echo "build 2 (esp32c6) ..."; build "$work/second-and-longer-directory-name/repo" "$work/second-and-longer-directory-name/build" esp32c6
outputs "$work/a/build" riscv32-esp-elf- "$work/out1"
outputs "$work/second-and-longer-directory-name/build" riscv32-esp-elf- "$work/out2"
count="$(find "$work/out1" -type f | wc -l)"
[ "$count" -ge 35 ] || { echo "error: only $count files to compare"; exit 1; }
rc=0
if diff -r "$work/out1" "$work/out2"; then
  (cd "$work/out1" && sha256sum ./*.bin)
  echo "PASS reproducible: $count files are byte for byte equal"
else
  echo "FAIL: the two builds differ (files above)"
  diff <(strings "$work/out1/kb_port_esp32_port_selftest.bin") <(strings "$work/out2/kb_port_esp32_port_selftest.bin") |
    head -20 || true
  echo "paths in the ELF that differ:"
  diff <(strings "$work/a/build/kb_port_esp32_port_selftest.elf" | grep / | LC_ALL=C sort -u) \
    <(strings "$work/second-and-longer-directory-name/build/kb_port_esp32_port_selftest.elf" | grep / | LC_ALL=C sort -u) |
    head -30 || true
  rc=1
fi

echo "build for the esp32s3 budgets ..."; build "$work/s3/repo" "$work/s3/build" esp32s3
python3 -I "$src/tools/size_budgets.py" --target esp32c6 --prefix riscv32-esp-elf- \
  --objects "$work/a/build/esp-idf/kb_port_esp32" || rc=1
python3 -I "$src/tools/size_budgets.py" --target esp32s3 --prefix xtensa-esp32s3-elf- \
  --objects "$work/s3/build/esp-idf/kb_port_esp32" || rc=1
exit "$rc"
