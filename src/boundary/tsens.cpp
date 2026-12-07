// Boundary file (deviations/boundary-files.yml): the die temperature sensor of ESP-IDF v5.5 behind
// sdk.hpp, for the chips that have one (CMakeLists.txt picks this file or its stand-in
// no_tsens.cpp). SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32 authors
#include <cstdint>

#include "driver/temperature_sensor.h"
#include "esp_err.h"
#include "sdk.hpp"

namespace kb::port::esp32::sdk {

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

} // namespace kb::port::esp32::sdk
