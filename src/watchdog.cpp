// Watchdog: the arm rules (refuse a second window, refuse a kick before the arm) over the TWDT,
// whose armed state is kept once per chip. Platform-free; every SDK call goes through sdk.hpp
// (src/boundary/watchdog.cpp). SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32
// authors
#include "kb/port/esp32/watchdog.hpp"

// Lock-free phases and counters shared between tasks (deviations/deviations.yml, DEV-003).
// misra-lint: ignore KB-CPP-012
#include <atomic>
#include <cstdint>

#include "kb/port/esp32/error.hpp"
#include "kb/utils/reset_reason.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/time.hpp"
#include "sdk.hpp"
#include "system_state.hpp"

namespace kb::port::esp32 {

kb::Status Watchdog::startHardware(kb::Milliseconds window) noexcept {
  detail::SystemState& state = detail::State();
  uint8_t expected = detail::kPhaseIdle;
  kb::Status status = kb::Status::Busy;
  if (state.twdt_phase.compare_exchange_strong(expected, detail::kPhaseStarting)) {
    int32_t err = sdk::TwdtConfigure(window.Count(), config_.idle_core_mask);
    if (err == esp_err::kOk) {
      err = sdk::TwdtSubscribeSelf();
    }
    status = error_.Set(MapEspErr(err), err);
    if (status == kb::Status::Ok) {
      state.twdt_window_ms.store(window.Count());
      state.twdt_phase.store(detail::kPhaseDone, std::memory_order_release);
    } else {
      state.twdt_phase.store(detail::kPhaseIdle);
    }
  } else if (expected == detail::kPhaseDone) {
    if (state.twdt_window_ms.load() == window.Count()) {
      // The same window: the calling task must be watched too (safe when it already is).
      const int32_t err = sdk::TwdtSubscribeSelf();
      status = error_.Set(MapEspErr(err), err);
    } else {
      status = error_.Set(kb::Status::AlreadyStarted, esp_err::kInvalidState);
    }
  } else {
    status = error_.Set(kb::Status::Busy, esp_err::kNotFinished); // another task is arming
  }
  return status;
}

kb::Status Watchdog::Arm(kb::Milliseconds window) noexcept {
  kb::Status status = kb::Status::InvalidArgument;
  if ((window.Count() > 0U) && (window.Count() <= config_.max_window.Count())) {
    status = startHardware(window);
  } else {
    status = error_.Set(kb::Status::InvalidArgument, esp_err::kInvalidArg);
  }
  return status;
}

void Watchdog::Kick() noexcept {
  bool reached = false;
  if (Armed()) {
    reached = (sdk::TwdtReset() == esp_err::kOk);
  }
  if (!reached) {
    static_cast<void>(refused_.fetch_add(1U, std::memory_order_relaxed));
  }
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static): the contract calls a member
kb::utils::ResetReason Watchdog::ResetCause() const noexcept {
  return detail::LatchedResetCause();
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static): the state is the chip's
bool Watchdog::Armed() const noexcept {
  return detail::State().twdt_phase.load(std::memory_order_acquire) == detail::kPhaseDone;
}

} // namespace kb::port::esp32
