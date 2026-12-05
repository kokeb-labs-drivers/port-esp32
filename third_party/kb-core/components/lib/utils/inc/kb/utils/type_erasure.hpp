/**
 * @file type_erasure.hpp
 * @brief kb::detail::ContextAs<T>: the one `void*` conversion behind every type-erased `*Ref` value
 * (ADR-0006 rule 5, ADR-0037 point 3).
 *
 * A `*Ref` is a non-owning value: a context pointer and a pointer to a constant table of function
 * pointers, made from any type that satisfies a contract. Each table entry gets the `void*` context
 * back as the one type its table was built for. That conversion is kb-core's one recorded library
 * deviation, DEV-KBC-004 (MISRA C++:2023 Rule 8.2.6), and it lives only here:
 * `kb/interfaces/refs.hpp` uses it for the contracts of `kb::interfaces`, and a product HAL's
 * application-facing `*Ref` values use it too, without a deviation of their own, because
 * applications may include `kb::utils` but not `kb::interfaces` (review finding M11).
 *
 * The conditions of the deviation are the conditions of using this helper: call it only from a
 * function table generated for T, and set the context and the table together in one constructor
 * template constrained by the contract, which `static_assert`s the contract again.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_UTILS_TYPE_ERASURE_HPP
#define KB_UTILS_TYPE_ERASURE_HPP

namespace kb::detail {

/**
 * @brief A *Ref's context back as the type its function table was built for: the one conversion of
 * DEV-KBC-004.
 * @tparam T The implementation type; only a table generated for T calls this with a context made
 * from a T.
 */
template <typename T>
[[nodiscard]] T& ContextAs(void* self) noexcept {
  // codeql::misra_deviation_next_line(DEV-KBC-004)
  return *static_cast<T*>(self);
}

/** @brief The const form of ContextAs, for const members. */
template <typename T>
[[nodiscard]] const T& ContextAs(const void* self) noexcept {
  // codeql::misra_deviation_next_line(DEV-KBC-004)
  return *static_cast<const T*>(self);
}

} // namespace kb::detail

#endif // KB_UTILS_TYPE_ERASURE_HPP
