// Fuzzes the CAN receive path over the ESP-IDF v5 TWAI fake: frames as a controller could hand them
// over, with any data length code, taken with CanController::Receive(). The delivered length is at
// most 8 and the delivered bytes are the frame's. Host-only test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#include <cstddef>
#include <cstdint>

#include "fake_esp_idf.hpp"
#include "fuzz_input.hpp"
#include "kb/port/esp32/can.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, std::size_t size) {
  fake::Reset();
  FuzzInput in{data, size};
  kb::port::esp32::CanConfig config{};
  config.tx_pin = 21;
  config.rx_pin = 22;
  kb::port::esp32::CanController can{config};
  FUZZ_CHECK(can.EnsureReady() == kb::Status::Ok);
  while (!in.Done()) {
    twai_message_t message{};
    message.identifier = in.Long();
    message.flags = in.Long();
    message.data_length_code = in.Byte();
    for (uint8_t& byte : message.data) {
      byte = in.Byte();
    }
    fake::TwaiFeed(message);
    kb::iface::CanFrame frame{};
    FUZZ_CHECK(can.Receive(frame, kb::Milliseconds{0U}) == kb::Status::Ok);
    FUZZ_CHECK(frame.id == message.identifier);
    FUZZ_CHECK(frame.extended == ((message.flags & TWAI_MSG_FLAG_EXTD) != 0U));
    FUZZ_CHECK(frame.remote == ((message.flags & TWAI_MSG_FLAG_RTR) != 0U));
    FUZZ_CHECK(frame.dlc == ((message.data_length_code > 8U) ? 8U : message.data_length_code));
    for (std::size_t i = 0U; i < frame.data.size(); ++i) {
      FUZZ_CHECK(frame.data[i] == ((i < frame.dlc) ? message.data[i] : 0U));
    }
  }
  return 0;
}
