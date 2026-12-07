// Boundary file (deviations/boundary-files.yml): the reset reason, restart and die temperature
// sensor of ESP-IDF v5.5 behind sdk.hpp. SPDX-License-Identifier: MIT Copyright (c) 2026 The
// port-esp32 authors
#include <cstdint>

#include "driver/temperature_sensor.h"
#include "esp_err.h"
#include "esp_system.h"
#include "kb/port/esp32/system.hpp"
#include "sdk.hpp"
#include "soc/soc_caps.h"

namespace kb::port::esp32 {

// The values the logic maps, checked against the SDK: a change there stops the build.
static_assert(esp_reset_code::kUnknown == static_cast<int32_t>(ESP_RST_UNKNOWN));
static_assert(esp_reset_code::kPowerOn == static_cast<int32_t>(ESP_RST_POWERON));
static_assert(esp_reset_code::kExternal == static_cast<int32_t>(ESP_RST_EXT));
static_assert(esp_reset_code::kSoftware == static_cast<int32_t>(ESP_RST_SW));
static_assert(esp_reset_code::kPanic == static_cast<int32_t>(ESP_RST_PANIC));
static_assert(esp_reset_code::kIntWdt == static_cast<int32_t>(ESP_RST_INT_WDT));
static_assert(esp_reset_code::kTaskWdt == static_cast<int32_t>(ESP_RST_TASK_WDT));
static_assert(esp_reset_code::kOtherWdt == static_cast<int32_t>(ESP_RST_WDT));
static_assert(esp_reset_code::kDeepSleep == static_cast<int32_t>(ESP_RST_DEEPSLEEP));
static_assert(esp_reset_code::kBrownout == static_cast<int32_t>(ESP_RST_BROWNOUT));
static_assert(esp_reset_code::kSdio == static_cast<int32_t>(ESP_RST_SDIO));
static_assert(esp_reset_code::kUsb == static_cast<int32_t>(ESP_RST_USB));
static_assert(esp_reset_code::kJtag == static_cast<int32_t>(ESP_RST_JTAG));
static_assert(esp_reset_code::kEfuse == static_cast<int32_t>(ESP_RST_EFUSE));

namespace sdk {

int32_t ResetReasonRead() noexcept {
  return static_cast<int32_t>(esp_reset_reason());
}

void Restart() noexcept {
  esp_restart();
}

#ifdef SOC_TEMPERATURE_SENSOR_SUPPORTED
namespace {
temperature_sensor_handle_t g_sensor = nullptr; // the one sensor, installed by the first start
constexpr float kMilliPerDegree = 1000.0F;
constexpr float kPlausibleMinC =
    -300.0F; // a reading outside this is the sensor failing, not the die
constexpr float kPlausibleMaxC = 1000.0F;
} // namespace

int32_t DieTemperatureStart(int32_t min_c, int32_t max_c) noexcept {
  temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(min_c, max_c);
  int32_t err = static_cast<int32_t>(temperature_sensor_install(&config, &g_sensor));
  if (err == ESP_OK) {
    err = static_cast<int32_t>(temperature_sensor_enable(g_sensor));
    if (err != ESP_OK) {
      static_cast<void>(temperature_sensor_uninstall(g_sensor));
      g_sensor = nullptr;
    }
  }
  return err;
}

int32_t DieTemperatureRead(int32_t& milli_c) noexcept {
  float celsius = 0.0F;
  int32_t err = static_cast<int32_t>(temperature_sensor_get_celsius(g_sensor, &celsius));
  if (err == ESP_OK) {
    // A NaN fails both comparisons.
    if ((celsius > kPlausibleMinC) && (celsius < kPlausibleMaxC)) {
      milli_c = static_cast<int32_t>(celsius * kMilliPerDegree);
    } else {
      err = ESP_ERR_INVALID_RESPONSE;
    }
  }
  return err;
}
#else
int32_t DieTemperatureStart(int32_t, int32_t) noexcept {
  return ESP_ERR_NOT_SUPPORTED;
}

int32_t DieTemperatureRead(int32_t&) noexcept {
  return ESP_ERR_NOT_SUPPORTED;
}
#endif

} // namespace sdk
} // namespace kb::port::esp32
