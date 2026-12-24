// Fuzzes the CAN receive path over the ESP-IDF v6 node fake: any sequence of arriving frames (any
// data length code and payload length, CAN FD frames included) and Receive() calls, through the
// receive interrupt and its queue. Every delivered frame is a classic frame that did arrive, in
// order. Host-only test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <vector>

#include "fake_esp_idf.hpp"
#include "fuzz_input.hpp"
#include "kb/port/esp32/can.hpp"

namespace {
struct Arrived {
  uint32_t id;
  bool extended;
  bool remote;
  uint8_t dlc;
  std::vector<uint8_t> data;
};
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, std::size_t size) {
  fake::Reset();
  FuzzInput in{data, size};
  kb::port::esp32::CanConfig config{};
  config.tx_pin = 21;
  config.rx_pin = 22;
  config.rx_queue = static_cast<uint8_t>(1U + (in.Byte() % 8U));
  kb::port::esp32::CanController can{config};
  FUZZ_CHECK(can.EnsureReady() == kb::Status::Ok);
  std::deque<Arrived> queued; // what the port's queue must hold
  while (!in.Done()) {
    const uint8_t op = in.Byte();
    if ((op & 1U) != 0U) {
      kb::iface::CanFrame frame{};
      const kb::Status status = can.Receive(frame, kb::Milliseconds{0U});
      FUZZ_CHECK((status == kb::Status::Ok) == !queued.empty());
      if (status == kb::Status::Ok) {
        const Arrived& want = queued.front();
        FUZZ_CHECK((frame.id == want.id) && (frame.extended == want.extended));
        FUZZ_CHECK((frame.remote == want.remote) && (frame.dlc == want.dlc));
        for (std::size_t i = 0U; i < frame.data.size(); ++i) {
          FUZZ_CHECK(frame.data[i] == ((i < want.data.size()) ? want.data[i] : 0U));
        }
        queued.pop_front();
      }
    } else {
      Arrived frame{};
      frame.id = in.Long();
      frame.extended = (op & 2U) != 0U;
      frame.remote = (op & 4U) != 0U;
      const bool fd = (op & 8U) != 0U;
      const uint16_t dlc = in.Word();
      const std::size_t length = in.Byte() % 72U;
      for (std::size_t i = 0U; i < length; ++i) {
        frame.data.push_back(in.Byte());
      }
      fake::TwaiFeed(frame.id, frame.extended, frame.remote, dlc,
                     std::span<const uint8_t>{frame.data}, fd);
      if (!fd && (queued.size() < config.rx_queue)) {
        frame.dlc = static_cast<uint8_t>((dlc > 8U) ? 8U : dlc);
        if (frame.data.size() > 8U) {
          frame.data.resize(8U);
        }
        queued.push_back(frame);
      }
    }
  }
  return 0;
}
