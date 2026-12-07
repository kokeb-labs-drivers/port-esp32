// Boundary file (deviations/boundary-files.yml): the task watchdog (TWDT) calls of ESP-IDF v5.5
// behind sdk.hpp. SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32 authors
#include <cstdint>

#include "esp_err.h"
#include "esp_task_wdt.h"
#include "kb/port/esp32/watchdog.hpp"
#include "sdkconfig.h"
#include "sdk.hpp"

namespace kb::port::esp32::sdk {


int32_t TwdtConfigure(uint32_t timeout_ms, uint32_t idle_core_mask) noexcept {
  uint32_t mask = idle_core_mask;
  if (mask == kIdleFromSdkconfig) {
    mask = 0U;
#ifdef CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
    mask |= 1U;
#endif
#ifdef CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
    mask |= 2U;
#endif
  }
  const esp_task_wdt_config_t config = {
      .timeout_ms = timeout_ms,
      .idle_core_mask = mask,
      .trigger_panic = true,
  };
  int32_t err = static_cast<int32_t>(esp_task_wdt_reconfigure(&config));
  if (err == ESP_ERR_INVALID_STATE) {
    // Not initialised (the application turned the automatic start off): initialise it.
    err = static_cast<int32_t>(esp_task_wdt_init(&config));
  }
  return err;
}

int32_t TwdtSubscribeSelf() noexcept {
  int32_t err = static_cast<int32_t>(esp_task_wdt_status(nullptr));
  if (err != ESP_OK) {
    err = static_cast<int32_t>(esp_task_wdt_add(nullptr));
  }
  return err;
}

int32_t TwdtReset() noexcept {
  return static_cast<int32_t>(esp_task_wdt_reset());
}

} // namespace kb::port::esp32::sdk
