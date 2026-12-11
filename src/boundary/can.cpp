// Boundary file (deviations/boundary-files.yml): the TWAI (CAN) calls behind sdk.hpp, for chips
// with SOC_TWAI_SUPPORTED (CMakeLists.txt picks no_can.cpp for the others). Each function converts
// its arguments, calls the SDK and returns its esp_err_t; the handles live in the table below.
// ESP-IDF v5.5 has the handle API of driver/twai.h (twai_*_v2); ESP-IDF v6 removed it (the header
// is an #error) for the node API of esp_twai.h, which has no receive call, no frame copy on
// transmit and no stopped state. The version is chosen here and nowhere else
// (docs/peripherals/can.md, "ESP-IDF 6"): the v6 branch adds the receive queue, the transmit slots
// and the counters the platform-free logic expects, so CanController does not change.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The port-esp32 authors
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "kb/interfaces/types.hpp"
#include "kb/port/esp32/can.hpp"
#include "sdk.hpp"
#include "soc/soc_caps.h"
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
#include "esp_attr.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/queue.h"
#else
#include "driver/twai.h"
#endif

namespace kb::port::esp32::sdk {

namespace {
// A pin number as the SDK's gpio_num_t (-1 is GPIO_NUM_NC).
[[nodiscard]] gpio_num_t Pin(int16_t pin) noexcept {
  return static_cast<gpio_num_t>(pin);
}

constexpr uint64_t kMsPerSecond = 1000U;
// The port caps every wait at kMaxTimeout, so no conversion below reaches portMAX_DELAY.
static_assert((configTICK_RATE_HZ >= 1U) && (configTICK_RATE_HZ <= kMsPerSecond),
              "the tick conversions assume a tick of 1 ms or longer");
static_assert(((uint64_t{kMaxTimeout.Count()} + 1U) * configTICK_RATE_HZ) < portMAX_DELAY);

// Milliseconds to FreeRTOS ticks, rounded up, so a wait is never shorter than asked.
[[nodiscard]] TickType_t TicksCeil(uint32_t ms) noexcept {
  const uint64_t ticks =
      ((uint64_t{ms} * uint64_t{configTICK_RATE_HZ}) + (kMsPerSecond - 1U)) / kMsPerSecond;
  return static_cast<TickType_t>(ticks);
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
// --- ESP-IDF 6: the node API of esp_twai.h
// -------------------------------------------------------- The SDK's receive path is a callback in
// the interrupt and its transmit path keeps a pointer to the caller's frame until the frame is
// done, so the port owns a receive queue, the one transmit frame and the counters, in a static
// table with one entry per controller: no heap. Every field the interrupt touches is read and
// written with the compiler's atomic builtins (no <atomic> in the boundary).
// The most receive frames a controller can queue; a larger rx_queue is refused at open. 64 frames
// are 1 KiB of queue storage per controller.
constexpr uint32_t kMaxRxFrames = 64U;
constexpr uint32_t kFlagExtended = 1U;
constexpr uint32_t kFlagRemote = 2U;

// A received frame in the receive queue: what CanFrame carries, without a type of the interface.
struct RxItem {
  uint32_t id{0U};
  uint8_t flags{0U};
  uint8_t dlc{0U};
  std::array<uint8_t, kb::iface::kCanMaxDlc> data{};
};

// One table entry per controller. The port keeps ONE frame in the SDK at a time (see TwaiSend), so
// the SDK's own transmit queue is always empty and a bus-off can neither keep nor send frames
// queued before it: the frame in the hardware buffer is lost by the bus-off itself, and nothing
// waits behind it. The SDK holds a pointer to `frame` and its buffer until the frame is done, so
// the entry owns them. The port's own bookkeeping says when that is (`in_flight` and the gate
// token), from the SDK's callbacks: the SDK's own idle signal (twai_node_transmit_wait_all_done) is
// set late, through the timer task, and is not used. The queues are static (xQueueCreateStatic):
// their control blocks and storage are here.
struct TwaiPort {
  std::atomic<twai_node_handle_t> node{nullptr}; // read by the callbacks, so atomic
  QueueHandle_t rx{nullptr};   // RxItem queue, config.rx_queue (at most kMaxRxFrames) deep
  QueueHandle_t gate{nullptr}; // one token: whoever holds it may use `frame`
  StaticQueue_t rx_control{};
  std::array<uint8_t, kMaxRxFrames * sizeof(RxItem)> rx_storage{};
  StaticQueue_t gate_control{};
  std::array<uint8_t, sizeof(uint8_t)> gate_storage{};
  twai_frame_t frame{};
  std::array<uint8_t, kb::iface::kCanMaxDlc> data{};
  uint32_t in_flight{0U};  // 1 from before twai_node_transmit until the frame is done or forgotten
  uint32_t recovering{0U}; // set before twai_node_recover, cleared by the state-change callback
  uint32_t tx_failed{0U};  // transmit-done callbacks with is_tx_success false
  uint32_t rx_missed{0U};  // received frames dropped because the receive queue was full
};

IRAM_ATTR std::array<TwaiPort, SOC_TWAI_CONTROLLER_NUM>& TwaiPorts() noexcept {
  // codeql::misra_deviation_next_line(DEV-001)
  static std::array<TwaiPort, SOC_TWAI_CONTROLLER_NUM> ports{};
  return ports;
}

// The entry of the node a callback runs for. The callbacks ignore the SDK's user pointer, as the
// ADC callbacks do: nothing is converted from void*. nullptr: the node is not the port's (never).
[[nodiscard]] [[gnu::always_inline]] inline TwaiPort* PortOf(twai_node_handle_t node) noexcept {
  TwaiPort* found = nullptr;
  for (TwaiPort& port : TwaiPorts()) {
    if ((found == nullptr) && (port.node.load(std::memory_order_relaxed) == node)) {
      found = &port;
    }
  }
  return found;
}

[[nodiscard]] [[gnu::always_inline]] inline uint32_t FlagGet(const uint32_t& value) noexcept {
  return __atomic_load_n(&value, __ATOMIC_RELAXED);
}

[[gnu::always_inline]] inline void FlagPut(uint32_t& value, uint32_t to) noexcept {
  __atomic_store_n(&value, to, __ATOMIC_RELAXED);
}

[[gnu::always_inline]] inline void CountUp(uint32_t& value) noexcept {
  static_cast<void>(__atomic_fetch_add(&value, 1U, __ATOMIC_RELAXED));
}

// The SDK has no stopped state: a node that is not enabled reports bus-off, and the port enables
// the node at open and disables it only at close.
[[nodiscard]] CanState StateOf(const TwaiPort& port, twai_error_state_t state) noexcept {
  CanState out = CanState::Running;
  if (state == TWAI_ERROR_BUS_OFF) {
    out = (FlagGet(port.recovering) != 0U) ? CanState::Recovering : CanState::BusOff;
  }
  return out;
}

// Interrupt: the SDK has a received frame ready. Copy it out and queue it; a full queue drops the
// new frame and counts it (the queue of the v5 driver did the same).
IRAM_ATTR bool OnRxDone(twai_node_handle_t node, const twai_rx_done_event_data_t* /*edata*/,
                        void* user_ctx) {
  static_cast<void>(user_ctx);
  TwaiPort* const port = PortOf(node);
  std::array<uint8_t, kb::iface::kCanMaxDlc> bytes{};
  twai_frame_t frame{};
  frame.buffer = bytes.data();
  frame.buffer_len = bytes.size();
  BaseType_t woken = pdFALSE;
  // A CAN FD frame is not a classic frame: not delivered (the port is classic CAN, 2.0A/B).
  if ((port != nullptr) && (twai_node_receive_from_isr(node, &frame) == ESP_OK) &&
      (frame.header.fdf == 0U)) {
    RxItem item{};
    item.id = frame.header.id;
    item.flags = static_cast<uint8_t>(((frame.header.ide != 0U) ? kFlagExtended : 0U) |
                                      ((frame.header.rtr != 0U) ? kFlagRemote : 0U));
    item.dlc = (frame.header.dlc > kb::iface::kCanMaxDlc) ? kb::iface::kCanMaxDlc
                                                          : static_cast<uint8_t>(frame.header.dlc);
    item.data = bytes;
    if (xQueueSendFromISR(port->rx, &item, &woken) != pdTRUE) {
      CountUp(port->rx_missed);
    }
  }
  return woken == pdTRUE;
}

// Interrupt: the frame left the SDK (sent, or failed for good). Count a failure and give the turn
// back (the gate token), once. A frame lost by a bus-off gets here never; OnStateChange covers it.
IRAM_ATTR bool OnTxDone(twai_node_handle_t node, const twai_tx_done_event_data_t* edata,
                        void* user_ctx) {
  static_cast<void>(user_ctx);
  TwaiPort* const port = PortOf(node);
  BaseType_t woken = pdFALSE;
  if (port != nullptr) {
    if (!edata->is_tx_success) {
      CountUp(port->tx_failed);
    }
    if (__atomic_exchange_n(&port->in_flight, 0U, __ATOMIC_ACQ_REL) != 0U) {
      const uint8_t token = 0U;
      static_cast<void>(xQueueSendFromISR(port->gate, &token, &woken));
    }
  }
  return woken == pdTRUE;
}

// Interrupt: the node left bus-off, so a recovery that was running is over, and the SDK has
// forgotten the frame that was in the hardware buffer (no transmit-done for it): the turn comes
// back here. This runs before the SDK starts its transmit queue, which is empty (one frame at a
// time), so nothing is sent from the frame's storage after this.
IRAM_ATTR bool OnStateChange(twai_node_handle_t node, const twai_state_change_event_data_t* edata,
                             void* user_ctx) {
  static_cast<void>(user_ctx);
  TwaiPort* const port = PortOf(node);
  BaseType_t woken = pdFALSE;
  if ((port != nullptr) && (edata->old_sta == TWAI_ERROR_BUS_OFF) &&
      (edata->new_sta != TWAI_ERROR_BUS_OFF)) {
    FlagPut(port->recovering, 0U);
    if (__atomic_exchange_n(&port->in_flight, 0U, __ATOMIC_ACQ_REL) != 0U) {
      const uint8_t token = 0U;
      static_cast<void>(xQueueSendFromISR(port->gate, &token, &woken));
    }
  }
  return woken == pdTRUE;
}

// Everything TwaiOpen made after the node. The queues are static: deleting one only retires it.
void PortFree(TwaiPort& port) noexcept {
  port.node.store(nullptr, std::memory_order_relaxed); // first: no callback finds the entry
  if (port.rx != nullptr) {
    vQueueDelete(port.rx);
  }
  if (port.gate != nullptr) {
    vQueueDelete(port.gate);
  }
  port.node.store(nullptr, std::memory_order_relaxed);
  port.rx = nullptr;
  port.gate = nullptr;
  FlagPut(port.in_flight, 0U);
  FlagPut(port.recovering, 0U);
  FlagPut(port.tx_failed, 0U); // the counts start again at the next open, as the v5 driver's did
  FlagPut(port.rx_missed, 0U);
}

// The receive queue and the transmit gate (its one token in it), in the entry's own storage.
[[nodiscard]] esp_err_t PortAllocate(TwaiPort& port, const CanConfig& config) noexcept {
  port.rx = xQueueCreateStatic(config.rx_queue, static_cast<UBaseType_t>(sizeof(RxItem)),
                               port.rx_storage.data(), &port.rx_control);
  port.gate = xQueueCreateStatic(1U, static_cast<UBaseType_t>(sizeof(uint8_t)),
                                 port.gate_storage.data(), &port.gate_control);
  const uint8_t token = 0U;
  return ((port.rx != nullptr) && (port.gate != nullptr) &&
          (xQueueSend(port.gate, &token, 0U) == pdTRUE))
             ? ESP_OK
             : ESP_ERR_NO_MEM;
}

[[nodiscard]] esp_err_t NodeCreate(TwaiPort& port, const CanConfig& config) noexcept {
  twai_onchip_node_config_t node{};
  node.io_cfg.tx = Pin(config.tx_pin);
  node.io_cfg.rx = Pin(config.rx_pin);
  node.io_cfg.quanta_clk_out = Pin(-1);
  node.io_cfg.bus_off_indicator = Pin(-1);
  node.bit_timing.bitrate = config.bitrate;
  node.fail_retry_cnt = -1; // retransmit until acknowledged, as the v5 driver did
  node.tx_queue_depth = 1U; // the SDK never holds more than the frame in the hardware (TwaiSend)
  node.intr_priority = 1;   // ESP_INTR_FLAG_LEVEL1, as before
  node.flags.enable_self_test = (config.mode == CanMode::NoAck) ? 1U : 0U;
  node.flags.enable_listen_only = (config.mode == CanMode::ListenOnly) ? 1U : 0U;
  twai_event_callbacks_t callbacks{};
  callbacks.on_tx_done = OnTxDone;
  callbacks.on_rx_done = OnRxDone;
  callbacks.on_state_change = OnStateChange;
  twai_node_handle_t created = nullptr;
  esp_err_t err = twai_new_node_onchip(&node, &created);
  if (err == ESP_OK) {
    err = twai_node_register_event_callbacks(created, &callbacks, nullptr);
    if (err != ESP_OK) {
      static_cast<void>(twai_node_delete(created)); // never enabled
    } else {
      port.node.store(created, std::memory_order_relaxed);
    }
  }
  return err;
}
#else
std::array<twai_handle_t, SOC_TWAI_CONTROLLER_NUM>& TwaiHandles() noexcept {
  // codeql::misra_deviation_next_line(DEV-001)
  static std::array<twai_handle_t, SOC_TWAI_CONTROLLER_NUM> handles{};
  return handles;
}

[[nodiscard]] bool TimingFor(uint32_t bitrate, twai_timing_config_t& timing) noexcept {
  bool known = true;
  if (bitrate == 25000U) {
    timing = TWAI_TIMING_CONFIG_25KBITS();
  } else if (bitrate == 50000U) {
    timing = TWAI_TIMING_CONFIG_50KBITS();
  } else if (bitrate == 100000U) {
    timing = TWAI_TIMING_CONFIG_100KBITS();
  } else if (bitrate == 125000U) {
    timing = TWAI_TIMING_CONFIG_125KBITS();
  } else if (bitrate == 250000U) {
    timing = TWAI_TIMING_CONFIG_250KBITS();
  } else if (bitrate == 500000U) {
    timing = TWAI_TIMING_CONFIG_500KBITS();
  } else if (bitrate == 800000U) {
    timing = TWAI_TIMING_CONFIG_800KBITS();
  } else if (bitrate == 1000000U) {
    timing = TWAI_TIMING_CONFIG_1MBITS();
  } else {
    known = false;
  }
  return known;
}

[[nodiscard]] twai_mode_t ModeOf(CanMode mode) noexcept {
  twai_mode_t out = TWAI_MODE_NORMAL;
  if (mode == CanMode::NoAck) {
    out = TWAI_MODE_NO_ACK;
  } else if (mode == CanMode::ListenOnly) {
    out = TWAI_MODE_LISTEN_ONLY;
  } else {
    out = TWAI_MODE_NORMAL;
  }
  return out;
}

[[nodiscard]] CanState StateOf(twai_state_t state) noexcept {
  CanState out = CanState::Stopped;
  if (state == TWAI_STATE_RUNNING) {
    out = CanState::Running;
  } else if (state == TWAI_STATE_BUS_OFF) {
    out = CanState::BusOff;
  } else if (state == TWAI_STATE_RECOVERING) {
    out = CanState::Recovering;
  } else {
    out = CanState::Stopped;
  }
  return out;
}
#endif
} // namespace

uint8_t TwaiCount() noexcept {
  return static_cast<uint8_t>(SOC_TWAI_CONTROLLER_NUM);
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
int32_t TwaiOpen(const CanConfig& config) noexcept {
  TwaiPort& port = TwaiPorts()[config.controller];
  esp_err_t err = ESP_ERR_NOT_ALLOWED; // the controller is owned by another object
  if (config.rx_queue > kMaxRxFrames) {
    err = ESP_ERR_INVALID_ARG;
  } else if (port.node.load(std::memory_order_relaxed) == nullptr) {
    err = PortAllocate(port, config);
    if (err == ESP_OK) {
      err = NodeCreate(port, config);
    }
    if (err == ESP_OK) {
      err = twai_node_enable(port.node.load(std::memory_order_relaxed));
      if (err != ESP_OK) {
        static_cast<void>(twai_node_delete(
            port.node.load(std::memory_order_relaxed))); // never enabled: the SDK allows it
      }
    }
    if (err != ESP_OK) {
      PortFree(port);
    }
  } else {
    err = ESP_ERR_NOT_ALLOWED;
  }
  return err;
}

int32_t TwaiClose(uint8_t controller) noexcept {
  TwaiPort& port = TwaiPorts()[controller];
  esp_err_t err = ESP_OK;
  if (port.node.load(std::memory_order_relaxed) != nullptr) {
    // The SDK refuses to disable a bus-off node (it reports ESP_ERR_INVALID_STATE) but deletes it
    // all the same, so the result is not needed. After either call no callback runs.
    static_cast<void>(twai_node_disable(port.node.load(std::memory_order_relaxed)));
    FlagPut(port.recovering, 0U);
    err = twai_node_delete(port.node.load(std::memory_order_relaxed));
    if (err == ESP_OK) {
      PortFree(port); // the SDK no longer calls back: the queues may go
    }
  }
  return err;
}

// With the turn (the gate token) held, the SDK is done with the frame before: fill the port's one
// frame from the caller's and hand it over. Marked in flight before the call (the done callback may
// run at once). The turn comes back from a callback, or here when the SDK refused the frame.
[[nodiscard]] esp_err_t HandOver(TwaiPort& port, const kb::iface::CanFrame& frame) noexcept {
  port.frame = twai_frame_t{};
  port.frame.header.id = frame.id;
  port.frame.header.dlc = frame.dlc;
  port.frame.header.ide = frame.extended ? 1U : 0U;
  port.frame.header.rtr = frame.remote ? 1U : 0U;
  port.data = frame.data;
  if (!frame.remote && (frame.dlc != 0U)) {
    port.frame.buffer = port.data.data();
    port.frame.buffer_len = frame.dlc;
  }
  FlagPut(port.in_flight, 1U);
  // Timeout 0: the SDK is idle, so the frame goes straight to the hardware and never waits for
  // queue space (a wait here could block for ever).
  const esp_err_t err =
      twai_node_transmit(port.node.load(std::memory_order_relaxed), &port.frame, 0);
  if (err != ESP_OK) {
    FlagPut(port.in_flight, 0U);
    const uint8_t token = 0U;
    static_cast<void>(xQueueSend(port.gate, &token, 0U));
  }
  return err;
}

// One frame at a time. The v5.5 driver emptied its transmit queue when a bus-off recovery began,
// so a setpoint or an enable queued before a bus-off was never sent after it. The v6 SDK keeps its
// queue and sends it when the node is back, and has no call to empty it. So the port never lets a
// frame wait in the SDK: Send takes the gate token (the port's own queue, the caller's timeout
// rounded up), which comes back only when the SDK is done with the previous frame (its
// transmit-done callback) or has forgotten it (a bus-off ended), and only then hands the frame
// over. A bus-off then leaves nothing behind but the frame in the hardware buffer, which the SDK
// drops. A frame that is never acknowledged retries until the bus returns (as on v5.5), and every
// Send meanwhile times out.
int32_t TwaiSend(uint8_t controller, const kb::iface::CanFrame& frame,
                 uint32_t timeout_ms) noexcept {
  TwaiPort& port = TwaiPorts()[controller];
  twai_node_status_t status{};
  esp_err_t err = twai_node_get_info(port.node.load(std::memory_order_relaxed), &status, nullptr);
  // A bus-off node refuses at once, as the v5 driver did.
  if ((err == ESP_OK) && (status.state == TWAI_ERROR_BUS_OFF)) {
    err = ESP_ERR_INVALID_STATE;
  }
  uint8_t token = 0U;
  const bool taken =
      (err == ESP_OK) && (xQueueReceive(port.gate, &token, TicksCeil(timeout_ms)) == pdTRUE);
  if ((err == ESP_OK) && !taken) {
    // A bus-off while waiting keeps the turn until the recovery: say so, not Timeout.
    static_cast<void>(
        twai_node_get_info(port.node.load(std::memory_order_relaxed), &status, nullptr));
    err = (status.state == TWAI_ERROR_BUS_OFF) ? ESP_ERR_INVALID_STATE : ESP_ERR_TIMEOUT;
  }
  if (taken) {
    err = HandOver(port, frame);
  }
  return err;
}

int32_t TwaiReceive(uint8_t controller, kb::iface::CanFrame& frame, uint32_t timeout_ms) noexcept {
  RxItem item{};
  esp_err_t err = ESP_ERR_TIMEOUT;
  if (xQueueReceive(TwaiPorts()[controller].rx, &item, TicksCeil(timeout_ms)) == pdTRUE) {
    frame = kb::iface::CanFrame{};
    frame.id = item.id;
    frame.extended = (item.flags & kFlagExtended) != 0U;
    frame.remote = (item.flags & kFlagRemote) != 0U;
    frame.dlc = item.dlc;
    frame.data = item.data;
    err = ESP_OK;
  }
  return err;
}

int32_t TwaiStatus(uint8_t controller, CanStatus& status) noexcept {
  const TwaiPort& port = TwaiPorts()[controller];
  twai_node_status_t info{};
  twai_node_record_t record{};
  const esp_err_t err =
      twai_node_get_info(port.node.load(std::memory_order_relaxed), &info, &record);
  if (err == ESP_OK) {
    status.state = StateOf(port, info.state);
    status.tx_error_counter = info.tx_error_count;
    status.rx_error_counter = info.rx_error_count;
    status.tx_failed = FlagGet(port.tx_failed);
    status.rx_missed = FlagGet(port.rx_missed);
    status.bus_errors = record.bus_err_num;
  }
  return err;
}

int32_t TwaiRecover(uint8_t controller) noexcept {
  TwaiPort& port = TwaiPorts()[controller];
  FlagPut(port.recovering, 1U); // before the call: the callback may clear it at once
  const esp_err_t err = twai_node_recover(port.node.load(std::memory_order_relaxed));
  if (err != ESP_OK) {
    FlagPut(port.recovering, 0U);
  }
  return err;
}

// The SDK recovers into a running node (the v5.5 driver recovered into a stopped one), so there is
// never a stopped node to start.
int32_t TwaiStart(uint8_t /*controller*/) noexcept {
  return ESP_ERR_INVALID_STATE;
}
#else
int32_t TwaiOpen(const CanConfig& config) noexcept {
  twai_handle_t& handle = TwaiHandles()[config.controller];
  twai_timing_config_t timing{};
  esp_err_t err = ESP_ERR_NOT_ALLOWED; // the controller is owned by another object
  if (!TimingFor(config.bitrate, timing)) {
    err = ESP_ERR_INVALID_ARG;
  } else if (handle == nullptr) {
    twai_general_config_t general{};
    general.controller_id = static_cast<int>(config.controller);
    general.mode = ModeOf(config.mode);
    general.tx_io = Pin(config.tx_pin);
    general.rx_io = Pin(config.rx_pin);
    general.clkout_io = TWAI_IO_UNUSED;
    general.bus_off_io = TWAI_IO_UNUSED;
    general.tx_queue_len = config.tx_queue;
    general.rx_queue_len = config.rx_queue;
    general.alerts_enabled = TWAI_ALERT_NONE;
    general.clkout_divider = 0U;
    general.intr_flags = ESP_INTR_FLAG_LEVEL1;
    const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    err = twai_driver_install_v2(&general, &timing, &filter, &handle);
    if (err == ESP_OK) {
      err = twai_start_v2(handle);
      if (err != ESP_OK) {
        static_cast<void>(twai_driver_uninstall_v2(handle));
      }
    }
    if (err != ESP_OK) {
      handle = nullptr;
    }
  } else {
    err = ESP_ERR_NOT_ALLOWED;
  }
  return err;
}

int32_t TwaiClose(uint8_t controller) noexcept {
  twai_handle_t& handle = TwaiHandles()[controller];
  esp_err_t err = ESP_OK;
  if (handle != nullptr) {
    static_cast<void>(twai_stop_v2(handle)); // ESP_ERR_INVALID_STATE when already stopped
    err = twai_driver_uninstall_v2(handle);
    handle = nullptr;
  }
  return err;
}

int32_t TwaiSend(uint8_t controller, const kb::iface::CanFrame& frame,
                 uint32_t timeout_ms) noexcept {
  twai_message_t message{};
  message.identifier = frame.id;
  message.data_length_code = frame.dlc;
  message.flags =
      (frame.extended ? TWAI_MSG_FLAG_EXTD : 0U) | (frame.remote ? TWAI_MSG_FLAG_RTR : 0U);
  for (std::size_t i = 0U; i < frame.dlc; ++i) {
    message.data[i] = frame.data[i];
  }
  return twai_transmit_v2(TwaiHandles()[controller], &message, TicksCeil(timeout_ms));
}

int32_t TwaiReceive(uint8_t controller, kb::iface::CanFrame& frame, uint32_t timeout_ms) noexcept {
  twai_message_t message{};
  const esp_err_t err = twai_receive_v2(TwaiHandles()[controller], &message, TicksCeil(timeout_ms));
  if (err == ESP_OK) {
    frame = kb::iface::CanFrame{};
    frame.id = message.identifier;
    frame.extended = (message.flags & TWAI_MSG_FLAG_EXTD) != 0U;
    frame.remote = (message.flags & TWAI_MSG_FLAG_RTR) != 0U;
    frame.dlc = (message.data_length_code > kb::iface::kCanMaxDlc) ? kb::iface::kCanMaxDlc
                                                                   : message.data_length_code;
    for (std::size_t i = 0U; i < frame.dlc; ++i) {
      frame.data[i] = message.data[i];
    }
  }
  return err;
}

int32_t TwaiStatus(uint8_t controller, CanStatus& status) noexcept {
  twai_status_info_t info{};
  const esp_err_t err = twai_get_status_info_v2(TwaiHandles()[controller], &info);
  if (err == ESP_OK) {
    status.state = StateOf(info.state);
    status.tx_error_counter = info.tx_error_counter;
    status.rx_error_counter = info.rx_error_counter;
    status.tx_failed = info.tx_failed_count;
    status.rx_missed = info.rx_missed_count;
    status.bus_errors = info.bus_error_count;
  }
  return err;
}

int32_t TwaiRecover(uint8_t controller) noexcept {
  return twai_initiate_recovery_v2(TwaiHandles()[controller]);
}

int32_t TwaiStart(uint8_t controller) noexcept {
  return twai_start_v2(TwaiHandles()[controller]);
}
#endif

} // namespace kb::port::esp32::sdk
