// The atomics probe of kb::dma (ADR-0039 point 4): every method of CompletionLatch, the part's
// two-writer word, so the gate (cmake/kb_atomic_gate.cmake) proves on each Cortex-M core that it
// needs no __atomic_* library function.
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The kb-core authors
#include <cstdint>

#include "kb/dma/completion.hpp"

namespace kb::dma::probe {

uint32_t Probe(CompletionLatch& latch) noexcept;

uint32_t Probe(CompletionLatch& latch) noexcept {
  uint32_t sum = 0U;
  if (latch.Arm() && latch.Pending()) {
    ++sum;
  }
  if (latch.TryComplete() && latch.CompletionWaiting() && latch.TakeReport()) {
    ++sum;
  }
  if (latch.TryCancel() != CancelClaim::Nothing) {
    latch.FinishCancel();
    ++sum;
  }
  if (latch.Idle()) {
    ++sum;
  }
  return sum;
}

} // namespace kb::dma::probe
