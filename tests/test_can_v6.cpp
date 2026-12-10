// CanController over the fake ESP-IDF 6 node API (esp_twai.h): the receive queue, the transmit
// slots, the counters and the states the boundary adds on top of it. Test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The port-esp32 authors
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
    KB_CHECK_EQ(fake::TwaiDepth(), 5U);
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
  fails("xQueueCreate", ESP_ERR_NO_MEM, Status::Fault);
  fails("heap_caps_aligned_alloc", ESP_ERR_NO_MEM, Status::Fault);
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
  KB_CHECK_EQ(fake::TwaiInFlight(), 2U);
  f.dlc = 9U;
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::InvalidArgument);
  KB_CHECK_EQ(fake::Calls("twai_node_transmit"), 2U);
}

KB_TEST(
    "can v6: the transmit slots are the queue depth; a slot comes back when the frame is done") {
  Fresh();
  esp::CanController can{Config()}; // tx_queue 2
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame f = Frame(1U, 1U);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Timeout); // none free
  KB_CHECK_EQ(fake::Calls("twai_node_transmit"), 2U);
  fake::TwaiFinishTx(true);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  fake::TwaiFinishTx(false); // a failed frame frees its slot too and is counted
  fake::TwaiFinishTx(true);
  fake::TwaiFinishTx(true);
  KB_CHECK_EQ(fake::TwaiInFlight(), 0U);
  const kb::Result<esp::CanStatus> s = can.Status();
  KB_REQUIRE(s.IsOk());
  KB_CHECK_EQ(s.Value().tx_failed, 1U);
  for (uint32_t i = 0U; i < 6U; ++i) { // the slots are reused for ever
    KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
    fake::TwaiFinishTx(true);
  }
}

KB_TEST("can v6: a refused transmit gives its slot back") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame f = Frame(1U, 0U);
  for (uint32_t i = 0U; i < 4U; ++i) {
    fake::Fail("twai_node_transmit", ESP_ERR_INVALID_ARG);
    KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::InvalidArgument);
  }
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
  fake::Fail("twai_node_get_info", ESP_ERR_INVALID_ARG);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::InvalidArgument);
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

KB_TEST("can v6: a bus-off node refuses Send at once, even with every slot held") {
  Fresh();
  esp::CanController can{Config()};
  KB_REQUIRE(can.EnsureReady() == Status::Ok);
  const CanFrame f = Frame(1U, 1U);
  KB_CHECK_EQ(can.Send(f, kb::Milliseconds{1U}), Status::Ok);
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
