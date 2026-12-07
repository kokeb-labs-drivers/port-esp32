// System: the reset cause read once per boot, restart and the die temperature. Platform-free; every
// SDK call goes through sdk.hpp (src/boundary/system.cpp). SPDX-License-Identifier: MIT Copyright
// (c) 2026 The port-esp32 authors
#include "kb/port/esp32/system.hpp"

// Lock-free phases shared between tasks (deviations/deviations.yml, DEV-003).
// misra-lint: ignore KB-CPP-012
#include <atomic>
#include <cstdint>

#include "kb/port/esp32/error.hpp"
#include "kb/utils/reset_reason.hpp"
#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"
#include "sdk.hpp"
#include "system_state.hpp"

namespace kb::port::esp32 {

namespace {
// The range asked of the sensor, in degrees Celsius.
constexpr int32_t kSensorMinC = 20;
constexpr int32_t kSensorMaxC = 100;

// Starts the sensor once; Ok when it runs. One task sets it up; a second caller meanwhile gets
// Busy.
[[nodiscard]] int32_t StartSensor(detail::SystemState& state) noexcept {
  int32_t err = esp_err::kOk;
  uint8_t expected = detail::kPhaseIdle;
  if (state.tsens_phase.compare_exchange_strong(expected, detail::kPhaseStarting)) {
    err = sdk::DieTemperatureStart(kSensorMinC, kSensorMaxC);
    state.tsens_phase.store((err == esp_err::kOk) ? detail::kPhaseDone : detail::kPhaseIdle);
  } else if (expected == detail::kPhaseStarting) {
    err = esp_err::kNotFinished; // maps to Busy
  } else {
    err = esp_err::kOk; // already running
  }
  return err;
}
} // namespace

namespace detail {

SystemState& State() noexcept {
  // codeql::misra_deviation_next_line(DEV-003)
  static SystemState state{};
  return state;
}

kb::utils::ResetReason LatchedResetCause() noexcept {
  SystemState& state = State();
  if (state.cause.load() == kCauseUnread) {
    // The SDK's value does not change during a run, so two tasks racing here store the same value.
    uint8_t expected = kCauseUnread;
    static_cast<void>(state.cause.compare_exchange_strong(
        expected, static_cast<uint8_t>(MapEspResetReason(sdk::ResetReasonRead()))));
  }
  return static_cast<kb::utils::ResetReason>(state.cause.load());
}

} // namespace detail

kb::utils::ResetReason MapEspResetReason(int32_t code) noexcept {
  kb::utils::ResetReason reason = kb::utils::ResetReason::Unknown;
  switch (code) {
  case detail::esp_reset_code::kPowerOn:
    reason = kb::utils::ResetReason::PowerOn;
    break;
  case detail::esp_reset_code::kExternal:
    reason = kb::utils::ResetReason::External;
    break;
  case detail::esp_reset_code::kSoftware:
    reason = kb::utils::ResetReason::Software;
    break;
  case detail::esp_reset_code::kPanic:
  case detail::esp_reset_code::kCpuLockup:
    reason = kb::utils::ResetReason::Panic;
    break;
  case detail::esp_reset_code::kIntWdt:
  case detail::esp_reset_code::kTaskWdt:
  case detail::esp_reset_code::kOtherWdt:
    reason = kb::utils::ResetReason::Watchdog;
    break;
  case detail::esp_reset_code::kDeepSleep:
    reason = kb::utils::ResetReason::Wakeup;
    break;
  case detail::esp_reset_code::kBrownout:
  case detail::esp_reset_code::kPwrGlitch:
    reason = kb::utils::ResetReason::Brownout;
    break;
  case detail::esp_reset_code::kSdio:
  case detail::esp_reset_code::kUsb:
  case detail::esp_reset_code::kJtag:
  case detail::esp_reset_code::kEfuse:
    reason = kb::utils::ResetReason::Other;
    break;
  default:
    reason = kb::utils::ResetReason::Unknown;
    break;
  }
  return reason;
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static): the type is a handle to the chip
kb::utils::ResetReason System::ResetCause() const noexcept {
  return detail::LatchedResetCause();
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static): the type is a handle to the chip
void System::Restart() noexcept {
  sdk::Restart();
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static): the type is a handle to the chip
kb::Result<int32_t> System::DieTemperatureMilliCelsius() noexcept {
  int32_t err = StartSensor(detail::State());
  int32_t milli = 0;
  if (err == esp_err::kOk) {
    err = sdk::DieTemperatureRead(milli);
  }
  return (err == esp_err::kOk) ? kb::Result<int32_t>::Success(milli)
                               : kb::Result<int32_t>::Failure(MapEspErr(err), VendorCode(err));
}

} // namespace kb::port::esp32
