// Boundary file (deviations/boundary-files.yml): the stand-in for tsens.cpp on a chip without the
// die temperature sensor; every call reports Unsupported. SPDX-License-Identifier: MIT Copyright
// (c) 2026 The port-esp32 authors
#include <cstdint>

#include "esp_err.h"
#include "sdk.hpp"

namespace kb::port::esp32::sdk {

int32_t DieTemperatureStart(int32_t, int32_t) noexcept {
  return ESP_ERR_NOT_SUPPORTED;
}

int32_t DieTemperatureRead(int32_t&) noexcept {
  return ESP_ERR_NOT_SUPPORTED;
}

} // namespace kb::port::esp32::sdk
