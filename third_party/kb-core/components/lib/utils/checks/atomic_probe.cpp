// The atomics probe of kb::utils (ADR-0039 point 4): every read-modify-write helper of
// atomic_rmw.hpp, on every type it accepts, plus the plain loads and stores of those types.
// kb_parts_cross compiles this file for each Cortex-M core and the gate
// (cmake/kb_atomic_gate.cmake) fails when the object calls an __atomic_* or __sync_* library
// function, the call a core without read-modify-write instructions would need and arm-none-eabi
// does not ship. On Armv6-M the helpers take the masked body, so the object names
// kb_port_irq_save and kb_port_irq_restore instead.
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The kb-core authors
#include <atomic>
#include <cstdint>

#include "kb/utils/atomic_rmw.hpp"

namespace kb::utils::probe {

enum class Mode : uint8_t { Idle = 0U, Busy = 1U };

/// One of each operation on `a`, with external linkage so the compiler emits every instantiation.
template <typename T>
T Unsigned(std::atomic<T>& a, T v) noexcept {
  T expected = v;
  T sum = FetchAdd(a, v, std::memory_order_acq_rel);
  sum = static_cast<T>(sum + FetchSub(a, v, std::memory_order_acq_rel));
  sum = static_cast<T>(sum + FetchAnd(a, v, std::memory_order_acq_rel));
  sum = static_cast<T>(sum + FetchOr(a, v, std::memory_order_acq_rel));
  sum = static_cast<T>(sum + Exchange(a, v, std::memory_order_acq_rel));
  if (CompareExchange(a, expected, sum, std::memory_order_acq_rel)) {
    sum = static_cast<T>(sum + a.load(std::memory_order_acquire));
  }
  a.store(sum, std::memory_order_release);
  return sum;
}

uint32_t Probe(std::atomic<uint8_t>& u8, std::atomic<uint16_t>& u16, std::atomic<uint32_t>& u32,
               std::atomic<int32_t>& i32, std::atomic<bool>& flag,
               std::atomic<Mode>& mode) noexcept;

uint32_t Probe(std::atomic<uint8_t>& u8, std::atomic<uint16_t>& u16, std::atomic<uint32_t>& u32,
               std::atomic<int32_t>& i32, std::atomic<bool>& flag,
               std::atomic<Mode>& mode) noexcept {
  uint32_t sum = Unsigned<uint8_t>(u8, 1U);
  sum += Unsigned<uint16_t>(u16, 2U);
  sum += Unsigned<uint32_t>(u32, 3U);
  sum += static_cast<uint32_t>(FetchAdd(i32, 4, std::memory_order_relaxed));
  sum += static_cast<uint32_t>(FetchSub(i32, 5, std::memory_order_relaxed));
  bool idle = false;
  if (Exchange(flag, true, std::memory_order_acq_rel) ||
      CompareExchange(flag, idle, true, std::memory_order_acq_rel)) {
    ++sum;
  }
  Mode want = Mode::Idle;
  if (CompareExchange(mode, want, Mode::Busy, std::memory_order_release) ||
      (Exchange(mode, Mode::Idle, std::memory_order_acq_rel) == Mode::Busy)) {
    ++sum;
  }
  return sum;
}

} // namespace kb::utils::probe
