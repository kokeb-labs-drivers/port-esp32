// Fuzzes the decoding of raw ADC DMA result bytes (AdcStreamCore::Decode): any frame length, any
// bytes, any index. A decoded sample stays inside the chip's channel range and survives a round
// trip through Encode(). Host-only test code. SPDX-License-Identifier: MIT Copyright (c) 2026 Kokeb
// Labs
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "fuzz_input.hpp"
#include "kb/port/esp32/adc_stream.hpp"
#include "soc/soc_caps.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, std::size_t size) {
  using Core = kb::port::esp32::AdcStreamCore;
  FuzzInput in{data, size};
  const std::size_t index = in.Word();
  std::vector<uint8_t> frame; // exactly as long as the input says: ASan sees a read past it
  while (!in.Done()) {
    frame.push_back(in.Byte());
  }
  kb::port::esp32::AdcSample sample{};
  const kb::Status status = Core::Decode(frame, index, sample);
  constexpr std::size_t kWidth = SOC_ADC_DIGI_RESULT_BYTES;
  FUZZ_CHECK((status == kb::Status::OutOfRange) == (index >= (frame.size() / kWidth)));
  if (status == kb::Status::Ok) {
    FUZZ_CHECK(sample.channel < SOC_ADC_MAX_CHANNEL_NUM);
    std::array<uint8_t, kWidth> bytes{};
    const std::array<kb::port::esp32::AdcSample, 1> one{sample};
    FUZZ_CHECK(Core::Encode(one, bytes) == kb::Status::Ok);
    kb::port::esp32::AdcSample again{};
    FUZZ_CHECK(Core::Decode(bytes, 0U, again) == kb::Status::Ok);
    FUZZ_CHECK((again.unit == sample.unit) && (again.channel == sample.channel) &&
               (again.raw == sample.raw));
  }
  return 0;
}
