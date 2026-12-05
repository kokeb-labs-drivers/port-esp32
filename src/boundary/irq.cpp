// Boundary file (deviations/boundary-files.yml): the interrupt-mask pair that kb-core's
// read-modify-write helpers (kb/utils/atomic_rmw.hpp, ADR-0039 of kb-core) call on a core without
// atomic instructions (ESP32-C2, ESP32-C3).
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The port-esp32 authors
//
// kb_port_irq_save() raises the interrupt level to FreeRTOS's maximum
// (portSET_INTERRUPT_MASK_FROM_ISR) and returns the level it replaced; kb_port_irq_restore(state)
// puts that level back. Why this pair of FreeRTOS macros:
//   - Task and interrupt context: the "FromISR" macros do not look at the caller's context,
//     take no lock and never block, so a kb handler may call the helpers from a task or from an
//     interrupt.
//   - Nesting: the state is the replaced level, so an inner save returns the raised level and
//     its restore leaves the interrupts masked until the outer restore. No counter, no per-task
//     data.
//   - No RTOS object: no mutex, no critical-section spinlock (portENTER_CRITICAL needs a task or
//     an ISR-specific variant and returns nothing to restore).
// Correct on one core, which is every ESP32 target whose core lacks the A extension (ESP32-C2,
// ESP32-C3). The helpers use this pair only on such a core; the dual-core targets (ESP32, ESP32-S3,
// ESP32-P4) and the other single-core targets have atomic instructions, so the pair is defined but
// never called there. Interrupts of a level above FreeRTOS's maximum (Xtensa high-priority level)
// are not masked; they cannot call kb code that uses the helpers (they may not use FreeRTOS or the
// port).
#include <cstdint>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"

// The declarations kb-core makes in kb/utils/atomic_rmw.hpp; repeated here until the pinned copy
// has that header.
extern "C" {
uint32_t kb_port_irq_save(void) noexcept;
void kb_port_irq_restore(uint32_t state) noexcept;
}

// In IRAM: the helpers run in interrupt handlers that must work while the flash cache is off.
extern "C" IRAM_ATTR uint32_t kb_port_irq_save(void) noexcept {
  return static_cast<uint32_t>(portSET_INTERRUPT_MASK_FROM_ISR());
}

extern "C" IRAM_ATTR void kb_port_irq_restore(uint32_t state) noexcept {
  portCLEAR_INTERRUPT_MASK_FROM_ISR(static_cast<UBaseType_t>(state));
}
