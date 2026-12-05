/**
 * @file atomic_rmw.hpp
 * @brief Read-modify-write on a `std::atomic` of 8 to 32 bits that works on every core kb-core
 * builds for (ADR-0039 point 3).
 *
 * kb-core's rule (ADR-0039): a value one context writes is updated with a load and a store, never a
 * read-modify-write. Where two contexts write the same word and the protocol needs one atomic step,
 * the code calls these functions instead of the `std::atomic` members:
 *
 * | Core | Body |
 * | --- | --- |
 * | Armv7-M, Armv7E-M, Armv8-M Main, Xtensa, RISC-V with the A extension, the host | the
 * `std::atomic` member, inline: the same instructions as calling it directly | | Armv6-M (M0, M0+),
 * Armv8-M Baseline (M23), RISC-V without the A extension | a relaxed load, the operation and a
 * relaxed store, between `kb_port_irq_save()` and `kb_port_irq_restore()` |
 *
 * The cores in the second row have no atomic read-modify-write instruction, and the compiler turns
 * a `std::atomic` member there into a call to a library function (`__atomic_fetch_add_4`, ...)
 * that `arm-none-eabi` does not ship. Here the port masks interrupts instead: on one core that
 * makes the step atomic against every other context, including interrupts, and against plain loads
 * and stores of the same word (each one instruction). The port defines the two functions
 * (port-stm32: `PRIMASK`; a multi-core Armv6-M chip adds its hardware spin lock). A port that has
 * not defined them fails to link on those cores, naming them. The body is chosen by the compiler's
 * own target macros: nothing is decided at run time. `KB_UTILS_ATOMIC_RMW_MASKED` set to 1 selects
 * the masked body on any core (the host tests use it).
 *
 * The masked compare-exchange never fails spuriously, so loops written for `compare_exchange_weak`
 * stay correct with `CompareExchange`. 64-bit atomics are not offered (ADR-0039 point 2).
 *
 * @code
 * std::atomic<uint32_t> violations{0U};
 * static_cast<void>(kb::utils::FetchAdd(violations, 1U, std::memory_order_relaxed));
 * uint8_t expected = kIdle;
 * if (kb::utils::CompareExchange(state, expected, kBusy, std::memory_order_acq_rel,
 * std::memory_order_acquire)) {}
 * @endcode
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_UTILS_ATOMIC_RMW_HPP
#define KB_UTILS_ATOMIC_RMW_HPP

#include <atomic>
#include <cstdint>
#include <type_traits>

#if defined(KB_UTILS_ATOMIC_RMW_MASKED)
#if (KB_UTILS_ATOMIC_RMW_MASKED != 0) && (KB_UTILS_ATOMIC_RMW_MASKED != 1)
#error "KB_UTILS_ATOMIC_RMW_MASKED must be 0 or 1"
#endif
#elif defined(__ARM_ARCH_6M__) || defined(__ARM_ARCH_8M_BASE__) ||                                 \
    (defined(__riscv) && !defined(__riscv_atomic))
/// 1 when this core has no atomic read-modify-write instruction, so the helpers take the masked
/// body; 0 otherwise. Set from the core's instruction-set macros; a build may define it to 0 or 1.
#define KB_UTILS_ATOMIC_RMW_MASKED 1
#else
/// 1 when this core has no atomic read-modify-write instruction, so the helpers take the masked
/// body; 0 otherwise. Set from the core's instruction-set macros; a build may define it to 0 or 1.
#define KB_UTILS_ATOMIC_RMW_MASKED 0
#endif

#if KB_UTILS_ATOMIC_RMW_MASKED == 1
extern "C" {
/// Masks interrupts on this core (and takes the chip's spin lock on a multi-core part); returns the
/// state to restore. Defined by the port.
uint32_t kb_port_irq_save(void) noexcept;
/// Restores the state kb_port_irq_save() returned. Defined by the port.
void kb_port_irq_restore(uint32_t state) noexcept;
}
#endif

namespace kb::utils {

/// The types the functions take: integers and bool of at most 32 bits.
template <typename T>
concept AtomicWord =
    (std::is_integral_v<T> || std::is_enum_v<T>) && (sizeof(T) <= sizeof(uint32_t));

#if KB_UTILS_ATOMIC_RMW_MASKED == 1
namespace detail {
/// Runs `step(old) -> new` on `a` as one atomic step on a core without read-modify-write
/// instructions, and returns the old value. The signal fences keep the compiler from moving other
/// memory accesses across the mask.
template <AtomicWord T, typename Step>
T Masked(std::atomic<T>& a, Step step) noexcept {
  const uint32_t saved = kb_port_irq_save();
  std::atomic_signal_fence(std::memory_order_seq_cst);
  const T old = a.load(std::memory_order_relaxed);
  a.store(step(old), std::memory_order_relaxed);
  std::atomic_signal_fence(std::memory_order_seq_cst);
  kb_port_irq_restore(saved);
  return old;
}
} // namespace detail
#endif

/// `a += v` as one atomic step; returns the old value. Integers only.
template <AtomicWord T>
  requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
T FetchAdd(std::atomic<T>& a, std::type_identity_t<T> v, std::memory_order order) noexcept {
#if KB_UTILS_ATOMIC_RMW_MASKED == 1
  static_cast<void>(order);
  return detail::Masked(a, [v](T old) noexcept { return static_cast<T>(old + v); });
#else
  return a.fetch_add(v, order);
#endif
}

/// `a -= v` as one atomic step; returns the old value. Integers only.
template <AtomicWord T>
  requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
T FetchSub(std::atomic<T>& a, std::type_identity_t<T> v, std::memory_order order) noexcept {
#if KB_UTILS_ATOMIC_RMW_MASKED == 1
  static_cast<void>(order);
  return detail::Masked(a, [v](T old) noexcept { return static_cast<T>(old - v); });
#else
  return a.fetch_sub(v, order);
#endif
}

/// `a &= v` as one atomic step; returns the old value. Unsigned integers only.
template <AtomicWord T>
  requires(std::is_unsigned_v<T> && !std::is_same_v<T, bool>)
T FetchAnd(std::atomic<T>& a, std::type_identity_t<T> v, std::memory_order order) noexcept {
#if KB_UTILS_ATOMIC_RMW_MASKED == 1
  static_cast<void>(order);
  return detail::Masked(a, [v](T old) noexcept { return static_cast<T>(old & v); });
#else
  return a.fetch_and(v, order);
#endif
}

/// `a |= v` as one atomic step; returns the old value. Unsigned integers only.
template <AtomicWord T>
  requires(std::is_unsigned_v<T> && !std::is_same_v<T, bool>)
T FetchOr(std::atomic<T>& a, std::type_identity_t<T> v, std::memory_order order) noexcept {
#if KB_UTILS_ATOMIC_RMW_MASKED == 1
  static_cast<void>(order);
  return detail::Masked(a, [v](T old) noexcept { return static_cast<T>(old | v); });
#else
  return a.fetch_or(v, order);
#endif
}

/// `a = v` as one atomic step; returns the old value.
template <AtomicWord T>
T Exchange(std::atomic<T>& a, std::type_identity_t<T> v, std::memory_order order) noexcept {
#if KB_UTILS_ATOMIC_RMW_MASKED == 1
  static_cast<void>(order);
  return detail::Masked(a, [v](T) noexcept { return v; });
#else
  return a.exchange(v, order);
#endif
}

/// If `a == expected`, `a = desired` and true; otherwise `expected = a` and false. One atomic step,
/// never a spurious failure (the strong form).
template <AtomicWord T>
bool CompareExchange(std::atomic<T>& a, T& expected, std::type_identity_t<T> desired,
                     std::memory_order success, std::memory_order failure) noexcept {
#if KB_UTILS_ATOMIC_RMW_MASKED == 1
  static_cast<void>(success);
  static_cast<void>(failure);
  const T want = expected;
  const T old = detail::Masked(
      a, [want, desired](T current) noexcept { return (current == want) ? desired : current; });
  expected = old;
  return old == want;
#else
  return a.compare_exchange_strong(expected, desired, success, failure);
#endif
}

/// The failure order the standard derives from a single order: acq_rel -> acquire,
/// release -> relaxed, any other unchanged (a failed compare-exchange stores nothing).
constexpr std::memory_order FailureOrder(std::memory_order order) noexcept {
  std::memory_order failure = order;
  if (order == std::memory_order_acq_rel) {
    failure = std::memory_order_acquire;
  } else if (order == std::memory_order_release) {
    failure = std::memory_order_relaxed;
  } else {
    // every other order is valid as a failure order as it is
  }
  return failure;
}

/// CompareExchange with the failure order derived from `order` (FailureOrder).
template <AtomicWord T>
bool CompareExchange(std::atomic<T>& a, T& expected, std::type_identity_t<T> desired,
                     std::memory_order order) noexcept {
  return CompareExchange(a, expected, desired, order, FailureOrder(order));
}

} // namespace kb::utils

#endif // KB_UTILS_ATOMIC_RMW_HPP
