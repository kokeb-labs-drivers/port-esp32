// Watchdog over the fake task watchdog: the arm rules, the refused kick before the arm, the second
// object, the calling task, the SDK steps of the arm, and the kb-core Watchdog contract (the host
// fake's scenario run on both). Test code. SPDX-License-Identifier: MIT Copyright (c) 2026 The
// port-esp32 authors
#include <array>
#include <cstdint>

#include "kb/interfaces/host/host.hpp"
#include "kb/interfaces/interfaces.hpp"
#include "support.hpp"
#include "system_state.hpp"

namespace {
using kb::utils::ResetReason;

// A new boot: the port has not armed the watchdog or read the reset reason yet (a test seam, the
// state is the port's).
void NewBoot() {
  namespace detail = kb::port::esp32::detail;
  detail::State().cause.store(detail::kCauseUnread);
  detail::State().twdt_phase.store(detail::kPhaseIdle);
  detail::State().twdt_window_ms.store(0U);
  detail::State().tsens_phase.store(detail::kPhaseIdle);
}

// The statuses the kb-core contract test checks, in its order, for any Watchdog.
template <typename Dog>
std::array<Status, 6> ContractScenario(Dog& dog) {
  std::array<Status, 6> seen{};
  seen[0] = dog.Arm(kb::Milliseconds{0U});
  seen[1] = dog.Arm(kb::Milliseconds{kb_test::Rt(40000U)});
  seen[2] = dog.Arm(kb::Milliseconds{100U});
  seen[3] = dog.Arm(kb::Milliseconds{100U});
  seen[4] = dog.Arm(kb::Milliseconds{200U});
  dog.Kick();
  seen[5] = dog.Arm(kb::Milliseconds{100U});
  return seen;
}
} // namespace

static_assert(kb::iface::Watchdog<esp::Watchdog>);
static_assert(!std::is_copy_constructible_v<esp::Watchdog>);
static_assert(!std::is_move_constructible_v<esp::Watchdog>);

KB_TEST("watchdog: a kick before the arm is refused, counted and calls nothing") {
  Fresh();
  NewBoot();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  dog.Kick();
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reset"), 0U);
  KB_CHECK_EQ(dog.RefusedKicks(), 1U);
  KB_CHECK(!dog.Armed());
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{0U}),
              Status::InvalidArgument); // a refused window arms nothing
  dog.Kick();
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reset"), 0U);
  KB_CHECK_EQ(dog.RefusedKicks(), 2U);
  KB_REQUIRE(dog.Arm(kb::Milliseconds{100U}) == Status::Ok);
  KB_CHECK(dog.Armed());
  dog.Kick();
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reset"), 1U);
  KB_CHECK_EQ(dog.RefusedKicks(), 2U);
}

KB_TEST("watchdog: arm sets the timeout and panic, subscribes the task, and the same window again "
        "is Ok") {
  Fresh();
  NewBoot();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{0U}), Status::InvalidArgument);
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{30001U}), Status::InvalidArgument);
  KB_CHECK(FailedWith(dog.LastError(), Status::InvalidArgument, ESP_ERR_INVALID_ARG));
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reconfigure"), 0U);   // a refused window changes nothing
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{30000U}), Status::Ok); // the longest
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 30000U);
  KB_CHECK(fake::TwdtConfig().trigger_panic);
  KB_CHECK_EQ(fake::TwdtConfig().idle_core_mask,
              3U); // the default follows sdkconfig: both idle checks on
  KB_CHECK(fake::TwdtSubscribed(1));
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reconfigure"), 1U);
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_init"), 0U); // it was initialised already
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{30000U}), Status::Ok);
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reconfigure"), 1U); // nothing written again
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{500U}), Status::AlreadyStarted);
  KB_CHECK(FailedWith(dog.LastError(), Status::AlreadyStarted, ESP_ERR_INVALID_STATE));
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 30000U); // the running window was not rewritten
}

KB_TEST("watchdog: an explicit idle mask of 0 watches no idle task") {
  Fresh();
  NewBoot();
  esp::WatchdogConfig config{};
  config.idle_core_mask = 0U;
  esp::Watchdog dog{config};
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Ok);
  KB_CHECK_EQ(fake::TwdtConfig().idle_core_mask, 0U);
}

KB_TEST("watchdog: the window never shrinks and the idle mask and the longest window are the "
        "config's") {
  Fresh();
  NewBoot();
  esp::WatchdogConfig config{};
  config.max_window = kb::Milliseconds{2000U};
  config.idle_core_mask = 0x3U;
  esp::Watchdog dog{config};
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{2001U}), Status::InvalidArgument);
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{1U}), Status::Ok);
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 1U); // milliseconds as given, never rounded down
  KB_CHECK_EQ(fake::TwdtConfig().idle_core_mask, 0x3U);
}

KB_TEST("watchdog: a task watchdog the application did not start is initialised") {
  Fresh();
  NewBoot();
  fake::TwdtInitialised(false);
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Ok);
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_init"), 1U);
  KB_CHECK(fake::TwdtIsInitialised());
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 100U);
  KB_CHECK(fake::TwdtSubscribed(1));
}

KB_TEST("watchdog: a refused SDK step leaves the port unarmed and the arm can be retried") {
  Fresh();
  NewBoot();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  fake::Fail("esp_task_wdt_reconfigure", ESP_ERR_INVALID_ARG);
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::InvalidArgument);
  KB_CHECK(!dog.Armed());
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_add"), 0U);
  dog.Kick();
  KB_CHECK_EQ(dog.RefusedKicks(), 1U);
  fake::Fail("esp_task_wdt_add", ESP_ERR_NO_MEM);
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Fault);
  KB_CHECK(FailedWith(dog.LastError(), Status::Fault, ESP_ERR_NO_MEM));
  KB_CHECK(!dog.Armed());
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{200U}),
              Status::Ok); // another window is fine: nothing was armed
  KB_CHECK(dog.Armed());
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 200U);
  KB_CHECK(dog.LastError().IsOk());
}

KB_TEST("watchdog: a task that is subscribed already is not an error") {
  Fresh();
  NewBoot();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_REQUIRE(esp_task_wdt_add(nullptr) == ESP_OK); // the application subscribed this task itself
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Ok);
}

KB_TEST("watchdog: an arm in progress makes a second arm Busy and arms nothing") {
  Fresh();
  NewBoot();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  esp::Watchdog other{esp::WatchdogConfig{}};
  static Status inner = Status::Ok;
  static esp::Watchdog* second = &other;
  inner = Status::Ok;
  fake::Hook(
      "esp_task_wdt_reconfigure", [](void*) { inner = second->Arm(kb::Milliseconds{300U}); },
      nullptr);
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Ok);
  KB_CHECK_EQ(inner, Status::Busy);
  KB_CHECK(FailedWith(other.LastError(), Status::Busy, ESP_ERR_NOT_FINISHED));
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 100U);
}

KB_TEST("watchdog: a second object sees the first one's window and cannot change it") {
  Fresh();
  NewBoot();
  {
    esp::Watchdog first{esp::WatchdogConfig{}};
    KB_REQUIRE(first.Arm(kb::Milliseconds{100U}) == Status::Ok);
  }
  esp::Watchdog second{esp::WatchdogConfig{}};
  KB_CHECK(second.Armed()); // the TWDT stays armed after the object that armed it
  KB_CHECK_EQ(second.Arm(kb::Milliseconds{200U}), Status::AlreadyStarted);
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 100U);
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reconfigure"), 1U);
  KB_CHECK_EQ(second.Arm(kb::Milliseconds{100U}), Status::Ok);
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reconfigure"), 1U);
  second.Kick();
  KB_CHECK_EQ(second.RefusedKicks(), 0U);
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reset"), 1U);
}

KB_TEST("watchdog: the same window armed from another task subscribes that task too") {
  Fresh();
  NewBoot();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_REQUIRE(dog.Arm(kb::Milliseconds{100U}) == Status::Ok);
  fake::CurrentTask(2);
  KB_CHECK(!fake::TwdtSubscribed(2));
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Ok);
  KB_CHECK(fake::TwdtSubscribed(2));
  dog.Kick();
  KB_CHECK_EQ(dog.RefusedKicks(), 0U);
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Ok); // a task subscribed already is fine
  fake::CurrentTask(3);
  fake::Fail("esp_task_wdt_add", ESP_ERR_NO_MEM);
  KB_CHECK_EQ(dog.Arm(kb::Milliseconds{100U}), Status::Fault); // not watched: not Ok
  KB_CHECK_EQ(fake::TwdtConfig().timeout_ms, 100U);
}

KB_TEST("watchdog: a kick from a task the TWDT does not watch is refused and counted") {
  Fresh();
  NewBoot();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_REQUIRE(dog.Arm(kb::Milliseconds{100U}) == Status::Ok);
  fake::CurrentTask(2);
  dog.Kick();
  KB_CHECK_EQ(dog.RefusedKicks(), 1U);
  fake::CurrentTask(1);
  dog.Kick();
  KB_CHECK_EQ(dog.RefusedKicks(), 1U);
  KB_CHECK_EQ(fake::Calls("esp_task_wdt_reset"), 2U);
}

KB_TEST("watchdog: the reset cause is read from the SDK once for every object") {
  Fresh();
  NewBoot();
  fake::ResetReason(ESP_RST_TASK_WDT);
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_CHECK(dog.ResetCause() == ResetReason::Watchdog);
  KB_REQUIRE(dog.Arm(kb::Milliseconds{100U}) == Status::Ok);
  fake::ResetReason(ESP_RST_SW); // not this boot's cause
  esp::Watchdog other{esp::WatchdogConfig{}};
  KB_CHECK(other.ResetCause() == ResetReason::Watchdog);
  KB_CHECK(esp::System{}.ResetCause() == ResetReason::Watchdog);
  KB_CHECK_EQ(fake::Calls("esp_reset_reason"), 1U);
}

KB_TEST("watchdog: the kb-core contract scenario gives the host fake's answers") {
  Fresh();
  NewBoot();
  kb::iface::host::FakeWatchdog reference{};
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_CHECK(ContractScenario(dog) == ContractScenario(reference));
  kb::iface::WatchdogRef ref{dog};
  KB_CHECK(ref.Context() == &dog);
  ref.Kick();
  KB_CHECK_EQ(dog.RefusedKicks(), 0U);
  KB_CHECK(ref.ResetCause() == dog.ResetCause());
}
