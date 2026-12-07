// Boundary file (deviations/boundary-files.yml): the die temperature sensor of ESP-IDF v5.5 behind
// sdk.hpp, for the chips that have one (CMakeLists.txt picks this file or its stand-in
// no_tsens.cpp). SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32 authors
#include <cmath>
#include <cstdint>

#include "driver/temperature_sensor.h"
#include "esp_err.h"
#include "sdk.hpp"

namespace kb::port::esp32::sdk {

namespace {
// The one sensor, installed by the first start.
temperature_sensor_handle_t& Sensor() noexcept {
  // codeql::misra_deviation_next_line(DEV-001)
  static temperature_sensor_handle_t handle = nullptr;
  return handle;
}
constexpr float kMilliPerDegree = 1000.0F;
} // namespace

int32_t DieTemperatureStart(int32_t min_c, int32_t max_c) noexcept {
  temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(min_c, max_c);
  auto err = static_cast<int32_t>(temperature_sensor_install(&config, &Sensor()));
  if (err == ESP_OK) {
    err = static_cast<int32_t>(temperature_sensor_enable(Sensor()));
    if (err != ESP_OK) {
      static_cast<void>(temperature_sensor_uninstall(Sensor()));
      Sensor() = nullptr;
    }
  }
  return err;
}

int32_t DieTemperatureRead(int32_t& milli_c) noexcept {
  float celsius = 0.0F;
  auto err = static_cast<int32_t>(temperature_sensor_get_celsius(Sensor(), &celsius));
  if (err == ESP_OK) {
    if (std::isfinite(celsius)) { // NaN or infinity is the sensor failing, not a temperature
      milli_c = static_cast<int32_t>(celsius * kMilliPerDegree);
    } else {
      err = ESP_ERR_INVALID_RESPONSE;
    }
  }
  return err;
}

} // namespace kb::port::esp32::sdk
