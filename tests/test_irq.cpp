// The interrupt-mask pair (src/boundary/irq.cpp) over the fake FreeRTOS port layer. Test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The port-esp32 authors
#include "support.hpp"

extern "C" {
uint32_t kb_port_irq_save(void) noexcept;
void kb_port_irq_restore(uint32_t state) noexcept;
}

KB_TEST("irq: save masks the interrupts and restore opens them again") {
  Fresh();
  KB_CHECK_EQ(fake::IrqLevel(), 0U);
  const uint32_t state = kb_port_irq_save();
  KB_CHECK(fake::IrqLevel() != 0U);
  kb_port_irq_restore(state);
  KB_CHECK_EQ(fake::IrqLevel(), 0U);
  KB_CHECK_EQ(fake::Calls("xPortSetInterruptMaskFromISR"), 1U);
  KB_CHECK_EQ(fake::Calls("vPortClearInterruptMaskFromISR"), 1U);
}

KB_TEST("irq: nested pairs keep the interrupts masked until the outer restore") {
  Fresh();
  const uint32_t outer = kb_port_irq_save();
  const uint32_t inner = kb_port_irq_save();
  KB_CHECK(fake::IrqLevel() != 0U);
  kb_port_irq_restore(inner);
  KB_CHECK(fake::IrqLevel() != 0U); // still inside the outer pair
  kb_port_irq_restore(outer);
  KB_CHECK_EQ(fake::IrqLevel(), 0U);
}

KB_TEST("irq: restore returns to the level the save replaced, not to zero") {
  Fresh();
  fake::SetIrqLevel(2U); // the caller already runs with a partial mask
  const uint32_t state = kb_port_irq_save();
  KB_CHECK_EQ(state, 2U);
  kb_port_irq_restore(state);
  KB_CHECK_EQ(fake::IrqLevel(), 2U);
}
