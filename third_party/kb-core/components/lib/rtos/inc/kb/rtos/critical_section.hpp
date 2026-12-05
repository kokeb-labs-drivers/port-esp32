/**
 * @file critical_section.hpp
 * @brief kb::rtos::CriticalSection: masks interrupts and preemption for one short scope (RAII,
 * nests).
 *
 * Keep the scope to a few instructions (copying a value shared with an interrupt handler); never
 * block, sleep or call a kb-core function that may wait inside it.
 *
 * Two forms. `CriticalSection{lock}` over a SpinLock is the one for SMP targets (ADR-0037): it
 * masks interrupts on this core and takes that lock, so only a section on the same lock waits
 * (another core included). `CriticalSection{}` takes the backend's one global lock (a single
 * portMUX under ESP-IDF); it still excludes both cores but every such section contends with every
 * other. Use a SpinLock per shared object; the global form is kept for existing callers.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_RTOS_CRITICAL_SECTION_HPP
#define KB_RTOS_CRITICAL_SECTION_HPP

#include "kb/rtos/backend.hpp"

namespace kb::rtos {

/**
 * @brief A per-object spin lock for CriticalSection, in storage inside the object (no heap).
 * Create it once, where the data it guards lives; it is not copyable or movable, and must not be
 * held when it ends.
 */
class SpinLock {
public:
  SpinLock() noexcept {
    backend::SpinInit(storage_);
  }
  SpinLock(const SpinLock&) = delete;
  SpinLock& operator=(const SpinLock&) = delete;
  SpinLock(SpinLock&&) = delete;
  SpinLock& operator=(SpinLock&&) = delete;
  ~SpinLock() {
    backend::SpinDestroy(storage_);
  }

private:
  friend class CriticalSection;
  detail::SpinStorage storage_{};
};

/** @brief Enters a critical section on construction and leaves it on destruction. */
class CriticalSection {
public:
  /** @brief The backend's global critical section (the older form; prefer a SpinLock). */
  CriticalSection() noexcept {
    backend::EnterCritical();
  }
  /** @brief A critical section on `lock`: waits only for sections on the same lock. */
  explicit CriticalSection(SpinLock& lock) noexcept : lock_(&lock) {
    backend::SpinEnter(lock.storage_);
  }
  CriticalSection(const CriticalSection&) = delete;
  CriticalSection& operator=(const CriticalSection&) = delete;
  CriticalSection(CriticalSection&&) = delete;
  CriticalSection& operator=(CriticalSection&&) = delete;
  ~CriticalSection() {
    if (lock_ != nullptr) {
      backend::SpinExit(lock_->storage_);
    } else {
      backend::ExitCritical();
    }
  }

private:
  SpinLock* lock_{nullptr};
};

} // namespace kb::rtos

#endif // KB_RTOS_CRITICAL_SECTION_HPP
