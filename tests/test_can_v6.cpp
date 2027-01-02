// CanController over the fake ESP-IDF 6 node API (esp_twai.h): the receive queue, the transmit
// slots, the counters and the states the boundary adds on top of it. Test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#include <array>

#include "support.hpp"

namespace {
using kb::iface::CanFrame;

esp::CanConfig Config() {
  esp::CanConfig c{};
  c.controller = 0U;
  c.tx_pin = 21;
  c.rx_pin = 22;
  c.bitrate = 500000U;
  c.tx_queue = 2U;
  c.rx_queue = 2U;
  return c;
}

CanFrame Frame(uint32_t id, uint8_t dlc) {
  CanFrame f{};
  f.id = id;
  f.dlc = dlc;
  for (uint8_t i = 0U; i < dlc; ++i) {
    f.data[i] = static_cast<uint8_t>(0x10U + i);
  }
  return f;
}

void ReenterRelease(void* context) {
  KB_CHECK_EQ(static_cast<esp::CanController*>(context)->Release(), Status::Busy);
}
} // namespace

// The first open of controller 1 in this program: the port's table entry is as it was built.
KB_TEST(
    "can v6: a controller opened for the first time has counted nothing and is not recovering") {
  Fresh();
  esp::CanConfig c = Config();
  c.controller = 1U;
  esp::CanController can{c};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  const kb::Result<esp::CanStatus> status = can.Status();
  KB_REQUIRE(status.IsOk());
  KB_CHECK(status.Value().state == esp::CanState::BusOff);
  KB_CHECK_EQ(status.Value().tx_failed, 0U);
  KB_CHECK_EQ(status.Value().rx_missed, 0U);
}

KB_TEST(
    "can v6: EnsureReady makes one node, passes the bit rate and mode, and Release deletes it") {
  Fresh();
  const std::array<uint32_t, 8> rates{25000U,  50000U,  100000U, 125000U,
                                      250000U, 500000U, 800000U, 1000000U};
  for (std::size_t i = 0U; i < rates.size(); ++i) {
    esp::CanConfig c = Config();
    c.bitrate = rates[i];
    c.tx_queue = 5U;
    c.mode = (i == 0U) ? esp::CanMode::NoAck
                       : ((i == 1U) ? esp::CanMode::ListenOnly : esp::CanMode::Normal);
    esp::CanController can{c};
    KB_REQUIRE(can.EnsureReady() == Status::Ok);
    KB_CHECK_EQ(can.EnsureReady(), Status::Ok);
    KB_CHECK_EQ(fake::TwaiBitrate(), rates[i]);
    KB_CHECK_EQ(fake::TwaiDepth(), 1U); // the SDK never holds more than one frame (Send)
    KB_CHECK_EQ(fake::TwaiSelfTest(), i == 0U);
    KB_CHECK_EQ(fake::TwaiListenOnly(), i == 1U);
  }
  KB_CHECK_EQ(fake::TwaiNodesAlive(), 0);
  KB_CHECK_EQ(fake::Calls("twai_new_node_onchip"), 8U);
  esp::CanConfig c = Config();
  c.bitrate = 333333U;
  esp::CanController odd{c};
  KB_CHECK_EQ(odd.EnsureReady(), Status::InvalidArgument);
  KB_CHECK_EQ(fake::Calls("twai_new_node_onchip"), 8U); // refused before the SDK
}

KB_TEST("can v6: the node gets the pins, unlimited retransmission and interrupt level 1") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::TwaiTxPin(), 21);
  KB_CHECK_EQ(fake::TwaiRxPin(), 22);
  KB_CHECK_EQ(fake::TwaiRetryCount(), -1); // retransmit until acknowledged, as v5.5
  KB_CHECK_EQ(fake::TwaiInterruptPriority(), 1);
}

KB_TEST("can v6: a second owner and every setup failure leave nothing behind") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  esp::CanController second{Config()};
  KB_CHECK_EQ(second.EnsureReady(), Status::Busy);
  KB_CHECK_EQ(can.Release(), Status::Ok);
  const auto fails = [&can](const char* function, esp_err_t err, Status expect) {
    fake::Fail(function, err);
    KB_CHECK_EQ(can.EnsureReady(), expect);
    KB_CHECK_EQ(fake::TwaiNodesAlive(), 0);
  };
  fails("xQueueCreateStatic", ESP_ERR_NO_MEM, Status::Fault);
  fails("xQueueSend", ESP_ERR_NO_MEM, Status::Fault); // the gate token
  fails("twai_new_node_onchip", ESP_ERR_NO_MEM, Status::Fault);
  fails("twai_node_register_event_callbacks", ESP_ERR_INVALID_STATE, Status::NotReady);
  fails("twai_node_enable", ESP_ERR_INVALID_STATE, Status::NotReady);
  KB_CHECK_EQ(can.EnsureReady(), Status::Ok); // and the controller is free again
  KB_CHECK_EQ(can.Release(), Status::Ok);
}

KB_TEST(
    "can v6: a node the SDK will not delete stays, with its queues, and the controller is Busy") {
  Fresh();
  esp::CanConfig c = Config();
  c.controller = 1U; // its table entry stays occupied after this test
  esp::CanController can{c};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::Fail("twai_node_delete", ESP_ERR_INVALID_STATE);
  KB_CHECK_EQ(can.Release(), Status::NotReady);
  KB_CHECK_EQ(fake::TwaiNodesAlive(), 1); // the SDK still owns it, so the port keeps its queues
  esp::CanController again{c};
  KB_CHECK_EQ(again.EnsureReady(), Status::Busy);
}

KB_TEST(
    "can v6: Send hands the SDK the identifier, flags and data, and keeps the frame until done") {
  Fresh();
  esp::CanController can{Config()};
  CanFrame f = Frame(0x18FEF100U, 3U);
  f.extended = true;
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::NotReady);
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{5U}), Status::Ok);
  KB_CHECK_EQ(fake::TwaiInFlight(), 1U);
  fake::TwaiFinishTx(true);
  CanFrame remote = Frame(0x123U, 4U);
  remote.remote = true;
  KB_CHECK_EQ(can.Send(remote, kb::Milliseconds{5U}), Status::Ok);
  KB_REQUIRE(fake::TwaiSent().size() == 2U);
  KB_CHECK_EQ(fake::TwaiSent()[0].id, 0x18FEF100U);
  KB_CHECK(fake::TwaiSent()[0].extended && !fake::TwaiSent()[0].remote);
  KB_CHECK_EQ(fake::TwaiSent()[0].dlc, 3U);
  KB_CHECK_EQ(fake::TwaiSent()[0].buffer_len, 3U);
  KB_CHECK_EQ(fake::TwaiSent()[0].data[2], 0x12U);
  KB_CHECK(fake::TwaiSent()[1].remote && !fake::TwaiSent()[1].extended);
  KB_CHECK_EQ(fake::TwaiSent()[1].dlc, 4U);
  KB_CHECK_EQ(fake::TwaiSent()[1].buffer_len, 0U); // a remote frame carries no data
  KB_CHECK_EQ(fake::TwaiInFlight(), 1U);
  f.dlc = 9U;
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::InvalidArgument);
  KB_CHECK_EQ(fake::Calls("twai_node_transmit"), 2U);
}

KB_TEST("can v6: Send hands over one frame at a time and waits until the SDK is done with it") {
  Fresh();
  esp::CanController can{Config()}; // tx_queue 2: the SDK is still given one frame, never two
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::TwaiDepth(), 1U);
  const CanFrame f = Frame(1U, 1U);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Timeout); // the first is not done
  KB_CHECK_EQ(fake::Calls("twai_node_transmit"), 1U);
  KB_CHECK_EQ(fake::TwaiInFlight(), 1U); // nothing waits in the SDK
  fake::TwaiFinishTx(false);             // a failed frame is done too, and counted
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  fake::TwaiFinishTx(true);
  KB_CHECK_EQ(fake::TwaiInFlight(), 0U);
  const kb::Result<esp::CanStatus> s = can.Status();
  KB_REQUIRE(s.IsOk());
  KB_CHECK_EQ(s.Value().tx_failed, 1U);
  for (uint32_t i = 0U; i < 6U; ++i) { // and the one frame of storage is reused for ever
    KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
    fake::TwaiFinishTx(true);
  }
  KB_CHECK_EQ(fake::TwaiSent().size(), 8U);
}

KB_TEST("can v6: a frame is not rewritten while the SDK still reads it") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame first = Frame(0x100U, 4U);
  KB_CHECK_EQ(can.Send(first, kb::Milliseconds{1U}), Status::Ok);
  CanFrame second = Frame(0x200U, 2U);
  second.data[0] = 0xEEU;
  KB_CHECK_EQ(can.Send(second, kb::Milliseconds{1U}), Status::Timeout);
  KB_REQUIRE(fake::TwaiWire().size() == 1U);
  KB_CHECK_EQ(fake::TwaiWire()[0].id, 0x100U); // the second never reached the storage
  KB_CHECK_EQ(fake::TwaiWire()[0].data[0], 0x10U);
}

KB_TEST("can v6: a refused call gives the turn back") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame f = Frame(1U, 0U);
  for (uint32_t i = 0U; i < 4U; ++i) {
    fake::Fail("twai_node_transmit", ESP_ERR_INVALID_ARG);
    KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::InvalidArgument);
  }
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  fake::TwaiFinishTx(true);
  fake::Fail("twai_node_get_info", ESP_ERR_INVALID_ARG);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::InvalidArgument);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok); // the turn came back each time
}

KB_TEST("can v6: a listen-only node refuses to send") {
  Fresh();
  esp::CanConfig c = Config();
  c.mode = esp::CanMode::ListenOnly;
  esp::CanController can{c};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(can.Send(Frame(1U, 1U), kb::Milliseconds{1U}), Status::Unsupported);
  KB_CHECK(FailedWith(can.LastError(), Status::Unsupported, ESP_ERR_NOT_SUPPORTED));
}

KB_TEST("can v6: Receive takes frames from the port's queue, oldest first, and counts drops") {
  Fresh();
  esp::CanController can{Config()}; // rx_queue 2
  CanFrame got{};
  KB_CHECK_EQ(can.Receive(got, kb::Milliseconds{1U}), Status::NotReady);
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const std::array<uint8_t, 8> data{1U, 2U, 3U, 4U, 5U, 6U, 7U, 0x77U};
  fake::TwaiFeed(0x123U, false, false, 12U, data); // a non-compliant DLC is cut to 8
  fake::TwaiFeed(0x18FEF100U, true, true, 2U, data);
  fake::TwaiFeed(0x555U, false, false, 8U, data); // the queue is full: dropped, counted
  KB_CHECK_EQ(can.Receive(got, kb::Milliseconds{5U}), Status::Ok);
  KB_CHECK_EQ(got.id, 0x123U);
  KB_CHECK(!got.extended && !got.remote);
  KB_CHECK_EQ(got.dlc, 8U);
  KB_CHECK_EQ(got.data[7], 0x77U);
  KB_CHECK_EQ(can.Receive(got, kb::Milliseconds{5U}), Status::Ok);
  KB_CHECK_EQ(got.id, 0x18FEF100U);
  KB_CHECK(got.extended && got.remote);
  KB_CHECK_EQ(got.dlc, 2U);
  KB_CHECK_EQ(can.Receive(got, kb::Milliseconds{5U}), Status::Timeout);
  KB_CHECK(FailedWith(can.LastError(), Status::Timeout, ESP_ERR_TIMEOUT));
  KB_CHECK_EQ(can.Status().Value().rx_missed, 1U);
  fake::TwaiFeed(0x77U, false, false, 8U, data, true); // a CAN FD frame is not delivered
  KB_CHECK_EQ(can.Receive(got, kb::Milliseconds{1U}), Status::Timeout);
  KB_CHECK_EQ(can.Status().Value().rx_missed, 1U);
  fake::TwaiFeed(0x78U, false, false, 1U, data); // and the queue works again
  KB_CHECK_EQ(can.Receive(got, kb::Milliseconds{1U}), Status::Ok);
}

KB_TEST("can v6: Status maps the SDK's error state and the port's own stopped and recovering") {
  Fresh();
  esp::CanController can{Config()};
  KB_CHECK(FailedWith(can.Status(), Status::NotReady, ESP_ERR_INVALID_STATE));
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::TwaiErrors(7U, 3U, 1U);
  const kb::Result<esp::CanStatus> s = can.Status();
  KB_REQUIRE(s.IsOk());
  KB_CHECK(s.Value().state == esp::CanState::Running);
  KB_CHECK_EQ(s.Value().tx_error_counter, 7U);
  KB_CHECK_EQ(s.Value().rx_error_counter, 3U);
  KB_CHECK_EQ(s.Value().bus_errors, 1U);
  fake::TwaiNodeState(TWAI_ERROR_PASSIVE);
  KB_CHECK(can.Status().Value().state == esp::CanState::Running);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  KB_CHECK(can.Status().Value().state == esp::CanState::BusOff);
  fake::Fail("twai_node_get_info", ESP_ERR_INVALID_ARG);
  KB_CHECK(FailedWith(can.Status(), Status::InvalidArgument, ESP_ERR_INVALID_ARG));
}

KB_TEST("can v6: a bus-off node refuses Send at once, even with a frame still held") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame f = Frame(1U, 1U);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::BusError); // not Timeout
  KB_CHECK(FailedWith(can.LastError(), Status::BusError, ESP_ERR_INVALID_STATE));
}

KB_TEST(
    "can v6: Recover brings a bus-off node back without a restart; a running node is left alone") {
  Fresh();
  esp::CanController can{Config()};
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{10U}), Status::NotReady);
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{10U}), Status::Ok);
  KB_CHECK_EQ(fake::Calls("twai_node_recover"), 0U);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  fake::TwaiRecoveryReads(3U);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{10U}), Status::Ok);
  KB_CHECK_EQ(fake::Calls("twai_node_recover"), 1U);
  KB_CHECK_EQ(fake::Calls("twai_node_enable"), 1U); // the open only: no second start
  KB_CHECK(can.Status().Value().state == esp::CanState::Running);
  KB_CHECK_EQ(can.Send(Frame(1U, 0U), kb::Milliseconds{1U}), Status::Ok);
}

KB_TEST("can v6: Recover is bounded, and reports SDK failures") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  fake::TwaiRecoveryReads(1000000U);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{5U}), Status::Timeout);
  KB_CHECK(can.Status().Value().state == esp::CanState::Recovering); // still on its way
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{5U}), Status::Timeout);   // asked again: it only waits
  KB_CHECK_EQ(fake::Calls("twai_node_recover"), 1U);
  fake::TwaiNodeState(TWAI_ERROR_ACTIVE); // the SDK's state change: the recovery is over
  KB_CHECK(can.Status().Value().state == esp::CanState::Running);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  fake::Fail("twai_node_recover", ESP_ERR_INVALID_STATE);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{5U}), Status::NotReady);
  KB_CHECK(can.Status().Value().state == esp::CanState::BusOff); // not recovering after a refusal
  fake::Fail("twai_node_get_info", ESP_FAIL);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{5U}), Status::Fault);
}

KB_TEST("can v6: every bus-off loses the frame in the hardware, and the port still sends") {
  Fresh();
  esp::CanController can{Config()}; // tx_queue 2
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame f = Frame(0x42U, 2U);
  for (uint32_t cycle = 0U; cycle < 5U; ++cycle) { // more cycles than the port has slots
    KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
    fake::TwaiNodeState(TWAI_ERROR_BUS_OFF); // the SDK ends the frame without a callback
    fake::TwaiRecoveryReads(1U);
    KB_CHECK_EQ(can.Recover(kb::Milliseconds{10U}), Status::Ok);
    KB_CHECK_EQ(fake::TwaiInFlight(), 0U);
  }
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(can.Status().Value().tx_failed, 0U); // a lost frame is not a callback
}

KB_TEST("can v6: no frame queued before a bus-off is sent after the recovery") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame setpoint = Frame(0x200U, 4U);
  KB_CHECK_EQ(can.Send(Frame(0x100U, 1U), kb::Milliseconds{1U}), Status::Ok); // in the hardware
  static_cast<void>(can.Send(setpoint, kb::Milliseconds{1U})); // a second frame, however it ends
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  fake::TwaiRecoveryReads(2U);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{10U}), Status::Ok);
  KB_CHECK_EQ(fake::TwaiInFlight(), 0U);
  for (const auto& on_wire : fake::TwaiWire()) {
    KB_CHECK(on_wire.id != 0x200U); // the setpoint never reached the bus
  }
  KB_CHECK_EQ(fake::TwaiWire().size(), 1U);
}

KB_TEST("can v6: Release works on a bus-off node, which the SDK will not disable") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  KB_CHECK_EQ(can.Release(), Status::Ok);
  KB_CHECK_EQ(fake::TwaiNodesAlive(), 0);
  KB_CHECK_EQ(fake::Calls("twai_node_disable"), 1U); // refused by the fake, as by the SDK
}

KB_TEST("can v6: a new node is enabled with its error counters at 0") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const kb::Result<esp::CanStatus> s = can.Status();
  KB_REQUIRE(s.IsOk());
  KB_CHECK_EQ(s.Value().tx_error_counter, 0U);
  KB_CHECK_EQ(s.Value().bus_errors, 0U);
}

KB_TEST("can v6: the CAN storage is static: no heap, and a receive queue over the cap is refused") {
  Fresh();
  esp::CanConfig c = Config();
  c.rx_queue = 64U; // the cap
  esp::CanController can{c};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::Calls("heap_caps_aligned_alloc"), 0U);
  KB_CHECK_EQ(fake::Calls("xQueueCreate"), 0U); // xQueueCreateStatic only
  KB_CHECK_EQ(can.Release(), Status::Ok);
  c.rx_queue = 65U;
  esp::CanController big{c};
  KB_CHECK_EQ(big.EnsureReady(), Status::InvalidArgument);
  KB_CHECK_EQ(fake::Calls("twai_new_node_onchip"), 1U); // refused before the SDK
  c = Config();
  c.tx_queue = 255U; // not a cap: the port gives the SDK one frame at a time
  esp::CanController tall{c};
  KB_CHECK_EQ(tall.EnsureReady(), Status::Ok);
}

KB_TEST("can v6: the callbacks find their controller by the node, not by the SDK's user pointer") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::TwaiUserContext(nullptr); // a port that trusted the pointer would crash on the next call
  const std::array<uint8_t, 8> data{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
  fake::TwaiFeed(0x321U, false, false, 3U, data);
  CanFrame got{};
  KB_CHECK_EQ(can.Receive(got, kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(got.id, 0x321U);
  KB_CHECK_EQ(can.Send(Frame(1U, 1U), kb::Milliseconds{1U}), Status::Ok);
  fake::TwaiFinishTx(false);
  KB_CHECK_EQ(can.Status().Value().tx_failed, 1U);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  fake::TwaiRecoveryReads(1U);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{10U}), Status::Ok); // the state-change callback ran
}

namespace {
void SetBusOff(void*) {
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
}
} // namespace

KB_TEST(
    "can v6: A done, B sent, C waits: C is never handed to the SDK, even if the SDK says idle") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::TwaiLateIdle(
      true); // twai_node_transmit_wait_all_done would answer OK while B is on the wire
  KB_CHECK_EQ(can.Send(Frame(0xA, 1U), kb::Milliseconds{1U}), Status::Ok);
  fake::TwaiFinishTx(true); // A is done: its callback gave the turn back
  KB_CHECK_EQ(can.Send(Frame(0xB, 2U), kb::Milliseconds{0U}), Status::Ok);      // at once
  KB_CHECK_EQ(can.Send(Frame(0xC, 3U), kb::Milliseconds{2U}), Status::Timeout); // B is on the wire
  KB_CHECK_EQ(fake::Calls("twai_node_transmit"), 2U);
  KB_CHECK_EQ(fake::TwaiInFlight(), 1U);  // nothing queued behind B
  KB_CHECK_EQ(fake::TwaiHeld().id, 0xBU); // and B's storage was not touched
  KB_CHECK_EQ(fake::TwaiHeld().dlc, 2U);
  KB_CHECK_EQ(can.Send(Frame(0xD, 4U), kb::Milliseconds{2U}), Status::Timeout); // D too
  KB_CHECK_EQ(fake::TwaiHeld().id, 0xBU);
  KB_CHECK_EQ(fake::Calls("twai_node_transmit_wait_all_done"), 0U); // the port does not ask the SDK
  // A bus-off while B is on the wire, then the recovery: C and D were never sent, nothing is.
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  fake::TwaiRecoveryReads(1U);
  KB_CHECK_EQ(can.Recover(kb::Milliseconds{10U}), Status::Ok);
  KB_CHECK_EQ(fake::TwaiInFlight(), 0U);
  KB_CHECK_EQ(fake::TwaiWire().size(), 2U);                                // A and B only
  KB_CHECK_EQ(can.Send(Frame(0xE, 1U), kb::Milliseconds{0U}), Status::Ok); // the turn is back
  KB_CHECK_EQ(fake::TwaiHeld().id, 0xEU);
}

KB_TEST("can v6: the turn comes back from the callbacks, not from the SDK's idle answer") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(can.Send(Frame(1U, 1U), kb::Milliseconds{0U}), Status::Ok);
  KB_CHECK_EQ(can.Send(Frame(2U, 1U), kb::Milliseconds{0U}), Status::Timeout); // 0 ms: never waits
  fake::TwaiFinishTx(true);
  KB_CHECK_EQ(can.Send(Frame(2U, 1U), kb::Milliseconds{0U}), Status::Ok);
}

KB_TEST("can v6: a bus-off while Send waits for the turn is BusError, not Timeout") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(can.Send(Frame(1U, 1U), kb::Milliseconds{1U}), Status::Ok);
  fake::Hook("xQueueReceive", SetBusOff, nullptr); // the bus-off happens during the wait
  KB_CHECK_EQ(can.Send(Frame(2U, 1U), kb::Milliseconds{3U}), Status::BusError);
  KB_CHECK(FailedWith(can.LastError(), Status::BusError, ESP_ERR_INVALID_STATE));
}

KB_TEST("can v6: the turn is waited for with the caller's timeout rounded up, and transmit never "
        "waits") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(can.Send(Frame(1U, 1U), kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(fake::TwaiLastTransmitTimeout(), 0);
  KB_CHECK_EQ(can.Send(Frame(2U, 1U), kb::Milliseconds{3U}), Status::Timeout);
  KB_CHECK_EQ(fake::QueueLastTicks(), 3U); // 1 kHz tick: 3 ms is 3 ticks
  KB_CHECK_EQ(can.Send(Frame(2U, 1U), kb::Milliseconds{1U}), Status::Timeout);
  KB_CHECK_EQ(fake::QueueLastTicks(), 1U);
}

KB_TEST("can v6: Release waits for running calls") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  fake::Hook("xQueueReceive", ReenterRelease, &can); // a Release from another task during Receive
  CanFrame frame{};
  KB_CHECK_EQ(can.Receive(frame, kb::kMaxMilliseconds), Status::Timeout);
  KB_CHECK_EQ(fake::TwaiNodesAlive(), 1);
  KB_CHECK_EQ(can.Release(), Status::Ok);
  KB_CHECK_EQ(fake::TwaiNodesAlive(), 0);
  KB_CHECK_EQ(can.Receive(frame, kb::Milliseconds{1U}), Status::NotReady);
}

KB_TEST("can v6: no CLKOUT or bus-off pin, both queues retired at Release, one byte is sent") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::TwaiClkoutPin(), -1);
  KB_CHECK_EQ(fake::TwaiBusOffPin(), -1);
  KB_CHECK_EQ(can.Send(Frame(1U, 1U), kb::Milliseconds{0U}), Status::Ok);
  KB_REQUIRE(fake::TwaiSent().size() == 1U);
  KB_CHECK_EQ(fake::TwaiSent()[0].buffer_len, 1U);
  KB_CHECK_EQ(fake::TwaiSent()[0].data[0], 0x10U);
  CanFrame frame{};
  KB_CHECK_EQ(can.Receive(frame, kb::Milliseconds{1001U}), Status::Timeout);
  KB_CHECK_EQ(fake::QueueLastTicks(), 1001U); // never shorter than asked
  KB_CHECK_EQ(can.Release(), Status::Ok);
  KB_CHECK_EQ(fake::Calls("vQueueDelete"), 2U);
}

KB_TEST("can v6: a bus-off node refuses a Send at once, without waiting for the turn") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(can.Send(Frame(1U, 1U), kb::Milliseconds{0U}), Status::Ok);
  fake::TwaiNodeState(TWAI_ERROR_BUS_OFF);
  const uint32_t waits = fake::Calls("xQueueReceive");
  KB_CHECK_EQ(can.Send(Frame(2U, 1U), kb::Milliseconds{500U}), Status::BusError);
  KB_CHECK_EQ(fake::Calls("xQueueReceive"), waits);
}
