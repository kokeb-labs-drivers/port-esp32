// Boundary file (deviations/boundary-files.yml): the stand-in for tsens.cpp on a chip without the
// die temperature sensor; every call reports Unsupported. SPDX-License-Identifier: MIT Copyright
// (c) 2026 The port-esp32 authors
#include <cstdint>

#include "esp_err.h"
#include "sdk.hpp"

namespace kb::port::esp32::sdk {

int32_t DieTemperatureStart([[maybe_unused]] int32_t min_c,
                            [[maybe_unused]] int32_t max_c) noexcept {
  return ESP_ERR_NOT_SUPPORTED;
}

int32_t DieTemperatureRead([[maybe_unused]] int32_t& milli_c) noexcept {
  return ESP_ERR_NOT_SUPPORTED;
}

} // namespace kb::port::esp32::sdk
