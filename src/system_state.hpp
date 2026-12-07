/**
 * @file system_state.hpp
 * @brief The state the port keeps once per chip, not per object: the reset cause read once per
 * boot, the armed phase and window of the task watchdog, and the die temperature sensor's setup
 * phase. Private to the port; platform-free. Defined in system.cpp, used by system.cpp and
 * watchdog.cpp.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The port-esp32 authors
 */
#ifndef KB_PORT_ESP32_SRC_SYSTEM_STATE_HPP
#define KB_PORT_ESP32_SRC_SYSTEM_STATE_HPP

// Lock-free phases shared between tasks (deviations/deviations.yml, DEV-003).
// misra-lint: ignore KB-CPP-012
#include <atomic>
#include <cstdint>

#include "kb/utils/reset_reason.hpp"

namespace kb::port::esp32::detail {

/** @brief A setup that one task at a time runs, and that stays done once it succeeded. */
inline constexpr uint8_t kPhaseIdle = 0U;
inline constexpr uint8_t kPhaseStarting = 1U; ///< See kPhaseIdle.
inline constexpr uint8_t kPhaseDone = 2U;     ///< See kPhaseIdle.
/** @brief The value of `SystemState::cause` before the reset reason was read. */
inline constexpr uint8_t kCauseUnread = 0xFFU;

struct SystemState {
  std::atomic<uint8_t> cause{kCauseUnread}; ///< A kb::utils::ResetReason once read.
  std::atomic<uint8_t> twdt_phase{kPhaseIdle};
  std::atomic<uint32_t> twdt_window_ms{0U}; ///< The window of the armed TWDT.
  std::atomic<uint8_t> tsens_phase{kPhaseIdle};
};

/** @brief The one state of the port. */
[[nodiscard]] SystemState& State() noexcept;

/** @brief The reset cause: reads the SDK on the first call only. */
[[nodiscard]] kb::utils::ResetReason LatchedResetCause() noexcept;

} // namespace kb::port::esp32::detail

#endif // KB_PORT_ESP32_SRC_SYSTEM_STATE_HPP
