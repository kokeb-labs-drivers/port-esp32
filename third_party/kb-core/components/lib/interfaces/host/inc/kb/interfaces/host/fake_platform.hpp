/**
 * @file fake_platform.hpp
 * @brief Host fake of the platform contract every product HAL needs (ADR-0037): a watchdog. Test
 * code, outside the MISRA claim.
 *
 * - FakeWatchdog: an armed window, kicks with the instant of the last kick from an attached
 * FakeClock, a settable reset cause, a largest window the "hardware" can hold, and `Expired()` for
 * the bite a test expects.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_INTERFACES_HOST_FAKE_PLATFORM_HPP
#define KB_INTERFACES_HOST_FAKE_PLATFORM_HPP

#include <cstdint>

#include "kb/interfaces/host/fake_pins.hpp"
#include "kb/interfaces/watchdog.hpp"
#include "kb/utils/fault_journal.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/time.hpp"

namespace kb::iface::host {

/** @brief A watchdog with a window, a kick log and a settable reset cause. */
class FakeWatchdog {
public:
  /** @brief Kicks are stamped with `clock` (null: instant 0). */
  void Attach(const FakeClock* clock) noexcept {
    clock_ = clock;
  }
  /** @brief The largest window the fake hardware holds (default 30 s). */
  void SetMaxWindow(kb::Milliseconds max) noexcept {
    max_ = max;
  }
  /** @brief The cause ResetCause() reports. */
  void SetResetCause(kb::utils::ResetReason cause) noexcept {
    cause_ = cause;
  }

  /** @brief Watchdog::Arm. */
  [[nodiscard]] kb::Status Arm(kb::Milliseconds window) noexcept {
    kb::Status s = kb::Status::Ok;
    if ((window.Count() == 0U) || (window > max_)) {
      s = kb::Status::InvalidArgument;
    } else if (armed_ && (window != window_)) {
      s = kb::Status::AlreadyStarted;
    } else {
      armed_ = true;
      window_ = window;
      last_kick_ = Stamp();
    }
    return s;
  }
  /** @brief Watchdog::Kick. */
  void Kick() noexcept {
    ++kicks_;
    last_kick_ = Stamp();
  }
  /** @brief Watchdog::ResetCause. */
  [[nodiscard]] kb::utils::ResetReason ResetCause() const noexcept {
    return cause_;
  }

  /** @brief True once armed. */
  [[nodiscard]] bool Armed() const noexcept {
    return armed_;
  }
  /** @brief The armed window. */
  [[nodiscard]] kb::Milliseconds Window() const noexcept {
    return window_;
  }
  /** @brief Kicks so far. */
  [[nodiscard]] uint32_t Kicks() const noexcept {
    return kicks_;
  }
  /** @brief True when armed and the window has passed at `now` since the last kick (the hardware
   * would bite). */
  [[nodiscard]] bool Expired(kb::Instant now) const noexcept {
    constexpr uint64_t kUsPerMs = 1000U;
    const uint64_t window_us = static_cast<uint64_t>(window_.Count()) * kUsPerMs;
    return armed_ && (kb::utils::ElapsedUs(now, last_kick_) >= window_us);
  }

private:
  [[nodiscard]] kb::Instant Stamp() const noexcept {
    return (clock_ != nullptr) ? clock_->Now() : kb::Instant{};
  }

  const FakeClock* clock_{nullptr};
  kb::Milliseconds max_{30000U};
  kb::Milliseconds window_{};
  kb::Instant last_kick_{};
  kb::utils::ResetReason cause_{kb::utils::ResetReason::PowerOn};
  uint32_t kicks_{0U};
  bool armed_{false};
};

static_assert(kb::iface::Watchdog<FakeWatchdog>, "FakeWatchdog satisfies Watchdog");

} // namespace kb::iface::host

#endif // KB_INTERFACES_HOST_FAKE_PLATFORM_HPP
