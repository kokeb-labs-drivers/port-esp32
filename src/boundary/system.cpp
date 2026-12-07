// Boundary file (deviations/boundary-files.yml): the reset reason and restart of ESP-IDF v5.5
// behind sdk.hpp (the die temperature sensor is tsens.cpp). SPDX-License-Identifier: MIT
// Copyright (c) 2026 The port-esp32 authors
#include <cstdint>

#include "esp_err.h"
#include "esp_system.h"
#include "kb/port/esp32/system.hpp"
#include "sdk.hpp"
#include "system_state.hpp"

namespace kb::port::esp32 {

// The values the logic maps, checked against the SDK: a change there stops the build.
static_assert(detail::esp_reset_code::kUnknown == static_cast<int32_t>(ESP_RST_UNKNOWN));
static_assert(detail::esp_reset_code::kPowerOn == static_cast<int32_t>(ESP_RST_POWERON));
static_assert(detail::esp_reset_code::kExternal == static_cast<int32_t>(ESP_RST_EXT));
static_assert(detail::esp_reset_code::kSoftware == static_cast<int32_t>(ESP_RST_SW));
static_assert(detail::esp_reset_code::kPanic == static_cast<int32_t>(ESP_RST_PANIC));
static_assert(detail::esp_reset_code::kIntWdt == static_cast<int32_t>(ESP_RST_INT_WDT));
static_assert(detail::esp_reset_code::kTaskWdt == static_cast<int32_t>(ESP_RST_TASK_WDT));
static_assert(detail::esp_reset_code::kOtherWdt == static_cast<int32_t>(ESP_RST_WDT));
static_assert(detail::esp_reset_code::kDeepSleep == static_cast<int32_t>(ESP_RST_DEEPSLEEP));
static_assert(detail::esp_reset_code::kBrownout == static_cast<int32_t>(ESP_RST_BROWNOUT));
static_assert(detail::esp_reset_code::kSdio == static_cast<int32_t>(ESP_RST_SDIO));
static_assert(detail::esp_reset_code::kUsb == static_cast<int32_t>(ESP_RST_USB));
static_assert(detail::esp_reset_code::kJtag == static_cast<int32_t>(ESP_RST_JTAG));
static_assert(detail::esp_reset_code::kEfuse == static_cast<int32_t>(ESP_RST_EFUSE));
static_assert(detail::esp_reset_code::kPwrGlitch == static_cast<int32_t>(ESP_RST_PWR_GLITCH));
static_assert(detail::esp_reset_code::kCpuLockup == static_cast<int32_t>(ESP_RST_CPU_LOCKUP));

namespace sdk {

int32_t ResetReasonRead() noexcept {
  return static_cast<int32_t>(esp_reset_reason());
}

void Restart() noexcept {
  esp_restart();
}

} // namespace sdk
} // namespace kb::port::esp32
