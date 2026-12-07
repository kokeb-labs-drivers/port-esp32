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

/** @brief The `esp_reset_reason_t` values this port maps (checked against the SDK in
 * src/boundary/system.cpp). */
namespace esp_reset_code {
inline constexpr int32_t kUnknown = 0;    ///< ESP_RST_UNKNOWN.
inline constexpr int32_t kPowerOn = 1;    ///< ESP_RST_POWERON.
inline constexpr int32_t kExternal = 2;   ///< ESP_RST_EXT.
inline constexpr int32_t kSoftware = 3;   ///< ESP_RST_SW.
inline constexpr int32_t kPanic = 4;      ///< ESP_RST_PANIC.
inline constexpr int32_t kIntWdt = 5;     ///< ESP_RST_INT_WDT.
inline constexpr int32_t kTaskWdt = 6;    ///< ESP_RST_TASK_WDT.
inline constexpr int32_t kOtherWdt = 7;   ///< ESP_RST_WDT.
inline constexpr int32_t kDeepSleep = 8;  ///< ESP_RST_DEEPSLEEP.
inline constexpr int32_t kBrownout = 9;   ///< ESP_RST_BROWNOUT.
inline constexpr int32_t kSdio = 10;      ///< ESP_RST_SDIO.
inline constexpr int32_t kUsb = 11;       ///< ESP_RST_USB.
inline constexpr int32_t kJtag = 12;      ///< ESP_RST_JTAG.
inline constexpr int32_t kEfuse = 13;     ///< ESP_RST_EFUSE.
inline constexpr int32_t kPwrGlitch = 14; ///< ESP_RST_PWR_GLITCH.
inline constexpr int32_t kCpuLockup = 15; ///< ESP_RST_CPU_LOCKUP.
} // namespace esp_reset_code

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
