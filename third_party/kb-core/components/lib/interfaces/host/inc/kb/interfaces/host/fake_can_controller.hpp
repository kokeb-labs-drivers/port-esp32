/**
 * @file fake_can_controller.hpp
 * @brief kb::iface::host::FakeCanController: a CanController with a simulated bus, for host tests
 * of a protocol stack (ADR-0042). Test code, outside the MISRA claim.
 *
 * The test plays the bus: Transmit() lets queued frames leave (in Loopback they come back to the
 * sink), Deliver() offers a received frame (filtered exactly, pushed to the sink, counted when the
 * sink refuses), LoseFrames() models a hardware overrun, SetErrorCounters() moves the fault
 * confinement state (a transmit counter above 255 is bus-off), FinishRecovery() ends a recovery.
 * Faults: FailConfigure() and FailStart() make those calls fail with a status;
 * SetLoopbackSupported(false) makes Loopback `Unsupported`.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_INTERFACES_HOST_FAKE_CAN_CONTROLLER_HPP
#define KB_INTERFACES_HOST_FAKE_CAN_CONTROLLER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "kb/interfaces/can_controller.hpp"
#include "kb/interfaces/types.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/time.hpp"

namespace kb::iface::host {

/** @brief The host CAN controller (see the file note). */
class FakeCanController {
public:
  /** @brief Frames kept in the transmit log. */
  static constexpr std::size_t kSentLog = 64U;
  /** @brief The most transmit slots. */
  static constexpr uint32_t kMaxTxSlots = 8U;

  /** @brief A controller with `tx_slots` transmit slots (1 to kMaxTxSlots). */
  explicit FakeCanController(uint32_t tx_slots = 3U) noexcept
      : tx_slots_((tx_slots == 0U) ? 1U : ((tx_slots > kMaxTxSlots) ? kMaxTxSlots : tx_slots)) {}

  // --- CanController
  /** @brief CanController::Configure. */
  [[nodiscard]] kb::Status Configure(const CanControllerConfig& config,
                                     std::span<const CanFilter> filters,
                                     CanRxSinkRef sink) noexcept {
    kb::Status status =
        (state_ != CanBusState::Stopped) ? kb::Status::Busy : CanConfigCheck(config, filters);
    if ((status == kb::Status::Ok) && (config.mode == CanMode::Loopback) && !loopback_) {
      status = kb::Status::Unsupported;
    }
    if ((status == kb::Status::Ok) && (fail_configure_ != kb::Status::Ok)) {
      status = fail_configure_;
    }
    if (status == kb::Status::Ok) {
      config_ = config;
      filter_count_ = filters.size();
      for (std::size_t i = 0U; i < filters.size(); ++i) {
        filters_[i] = filters[i];
      }
      sink_ = sink;
      status_ = CanControllerStatus{};
      queued_ = 0U;
    }
    return status;
  }
  /** @brief CanController::Start. */
  [[nodiscard]] kb::Status Start() noexcept {
    kb::Status status = kb::Status::Ok;
    if (!sink_.has_value()) {
      status = kb::Status::NotReady;
    } else if (fail_start_ != kb::Status::Ok) {
      status = fail_start_;
    } else if (state_ == CanBusState::Stopped) {
      status_.tx_errors = 0U;
      status_.rx_errors = 0U;
      state_ = CanBusState::ErrorActive;
    } else {
      // already on the bus
    }
    return status;
  }
  /** @brief CanController::Stop. */
  [[nodiscard]] kb::Status Stop() noexcept {
    state_ = CanBusState::Stopped;
    queued_ = 0U;
    return kb::Status::Ok;
  }
  /** @brief CanController::TrySend. */
  [[nodiscard]] kb::Status TrySend(const CanFrame& frame) noexcept {
    kb::Status status = kb::Status::Ok;
    if (!IsValidCanFrame(frame)) {
      status = kb::Status::InvalidArgument;
    } else if (state_ == CanBusState::Stopped) {
      status = kb::Status::NotReady;
    } else if (config_.mode == CanMode::ListenOnly) {
      status = kb::Status::Unsupported;
    } else if ((state_ == CanBusState::BusOff) || (state_ == CanBusState::Recovering)) {
      status = kb::Status::BusError;
    } else if (queued_ >= tx_slots_) {
      status = kb::Status::Full;
    } else {
      queue_[queued_] = frame;
      ++queued_;
    }
    return status;
  }
  /** @brief CanController::TxFree. */
  [[nodiscard]] uint32_t TxFree() const noexcept {
    return onBus() ? (tx_slots_ - queued_) : 0U;
  }
  /** @brief CanController::BusStatus. */
  [[nodiscard]] CanControllerStatus BusStatus() const noexcept {
    CanControllerStatus status = status_;
    status.state = state_;
    return status;
  }
  /** @brief CanController::StartRecovery. */
  [[nodiscard]] kb::Status StartRecovery() noexcept {
    kb::Status status = kb::Status::Ok;
    if (state_ == CanBusState::Stopped) {
      status = kb::Status::NotReady;
    } else if (state_ == CanBusState::BusOff) {
      state_ = CanBusState::Recovering;
    } else {
      // nothing to recover, or already recovering
    }
    return status;
  }

  // --- The simulated bus
  /** @brief Up to `count` queued frames leave, oldest first (Loopback: back to the sink at `at`).
   * Nothing leaves off the bus. Returns the number sent. */
  uint32_t Transmit(uint32_t count = kMaxTxSlots, kb::Instant at = kb::Instant{}) noexcept {
    uint32_t sent = 0U;
    while (onBus() && (sent < count) && (queued_ != 0U)) {
      const CanFrame frame = queue_[0];
      for (uint32_t i = 1U; i < queued_; ++i) {
        queue_[i - 1U] = queue_[i];
      }
      --queued_;
      if (sent_count_ < kSentLog) {
        sent_[sent_count_] = frame;
        ++sent_count_;
      }
      if (config_.mode == CanMode::Loopback) {
        static_cast<void>(Deliver(frame, at));
      }
      ++sent;
    }
    return sent;
  }
  /** @brief A frame on the bus at `at`: true when it passed the filters and the sink took it. */
  bool Deliver(const CanFrame& frame, kb::Instant at) noexcept {
    bool taken = false;
    const bool hears = onBus() && sink_.has_value() && IsValidCanFrame(frame);
    if (hears &&
        CanFiltersMatch(std::span<const CanFilter>{filters_}.first(filter_count_), frame)) {
      taken = sink_->Push(CanRxFrame{.frame = frame, .at = at});
      if (!taken) {
        ++status_.rx_lost;
      }
    }
    return taken;
  }
  /** @brief The hardware lost `count` frames (FIFO overrun). */
  void LoseFrames(uint32_t count) noexcept {
    status_.rx_lost += count;
  }
  /** @brief Sets TEC and REC on the bus; TEC above 255 is bus-off (queued frames lost; Automatic:
   * the recovery starts). */
  void SetErrorCounters(uint16_t tec, uint16_t rec) noexcept {
    if (onBus()) {
      status_.tx_errors = tec;
      status_.rx_errors = rec;
      if (tec > 255U) {
        ++status_.bus_off_count;
        queued_ = 0U;
        state_ = (config_.bus_off == CanBusOffPolicy::Automatic) ? CanBusState::Recovering
                                                                 : CanBusState::BusOff;
      } else if ((tec >= 128U) || (rec >= 128U)) {
        state_ = CanBusState::ErrorPassive;
      } else if ((tec >= 96U) || (rec >= 96U)) {
        state_ = CanBusState::ErrorWarning;
      } else {
        state_ = CanBusState::ErrorActive;
      }
    }
  }
  /** @brief 128 x 11 recessive bits seen: a recovering controller is error active again. */
  void FinishRecovery() noexcept {
    if (state_ == CanBusState::Recovering) {
      status_.tx_errors = 0U;
      status_.rx_errors = 0U;
      state_ = CanBusState::ErrorActive;
    }
  }

  // --- Faults and inspection
  /** @brief Configure fails with `status` (Ok clears). */
  void FailConfigure(kb::Status status) noexcept {
    fail_configure_ = status;
  }
  /** @brief Start fails with `status` (Ok clears). */
  void FailStart(kb::Status status) noexcept {
    fail_start_ = status;
  }
  /** @brief Whether the Loopback mode exists (default true). */
  void SetLoopbackSupported(bool supported) noexcept {
    loopback_ = supported;
  }
  /** @brief Frames that left, oldest first (the first kSentLog). */
  [[nodiscard]] std::span<const CanFrame> Sent() const noexcept {
    return std::span<const CanFrame>{sent_}.first(sent_count_);
  }
  /** @brief Frames queued, not yet sent. */
  [[nodiscard]] uint32_t Queued() const noexcept {
    return queued_;
  }
  /** @brief The configuration kept by the last successful Configure. */
  [[nodiscard]] const CanControllerConfig& Config() const noexcept {
    return config_;
  }
  /** @brief The filters kept by the last successful Configure. */
  [[nodiscard]] std::span<const CanFilter> Filters() const noexcept {
    return std::span<const CanFilter>{filters_}.first(filter_count_);
  }

private:
  [[nodiscard]] bool onBus() const noexcept {
    return (state_ == CanBusState::ErrorActive) || (state_ == CanBusState::ErrorWarning) ||
           (state_ == CanBusState::ErrorPassive);
  }

  uint32_t tx_slots_;
  CanBusState state_{CanBusState::Stopped};
  CanControllerConfig config_{};
  std::array<CanFilter, kCanMaxFilters> filters_{};
  std::size_t filter_count_{0U};
  std::optional<CanRxSinkRef> sink_{};
  CanControllerStatus status_{};
  std::array<CanFrame, kMaxTxSlots> queue_{};
  uint32_t queued_{0U};
  std::array<CanFrame, kSentLog> sent_{};
  std::size_t sent_count_{0U};
  kb::Status fail_configure_{kb::Status::Ok};
  kb::Status fail_start_{kb::Status::Ok};
  bool loopback_{true};
};

static_assert(kb::iface::CanController<FakeCanController>,
              "FakeCanController satisfies CanController");

} // namespace kb::iface::host

#endif // KB_INTERFACES_HOST_FAKE_CAN_CONTROLLER_HPP
