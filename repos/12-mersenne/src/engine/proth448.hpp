#pragma once

#include "engine/proth_field.hpp"

namespace llv::engine::proth448 {

using Field = Proth448;
using Field448 = Field::Element;

static_assert(sizeof(Field448) == 64, "Field448 must be 64 bytes");
static_assert(alignof(Field448) == 64, "Field448 must be 64-byte aligned");

inline constexpr Field448 ZERO = Field::ZERO;
inline constexpr Field448 ONE = Field::ONE;
inline constexpr Field448 Q = Field::Q;
inline constexpr Field448 Q_MINUS_1 = Field::Q_MINUS_1;
inline constexpr Field448 Q_MINUS_2 = Field::Q_MINUS_2;
inline constexpr Field448 R_MOD_Q = Field::R_MOD_Q;
inline constexpr Field448 R2_MOD_Q = Field::R2_MOD_Q;
inline constexpr Field448 PRIMITIVE_ROOT = Field::PRIMITIVE_ROOT;

inline constexpr int cmp(const Field448& a, const Field448& b) noexcept {
    return Field::cmp(a, b);
}

inline constexpr bool is_zero(const Field448& a) noexcept {
    return Field::is_zero(a);
}

inline constexpr bool gte_q(const Field448& a) noexcept {
    return Field::gte_q(a);
}

inline constexpr Field448 sub_q(const Field448& a) noexcept {
    return Field::sub_q(a);
}

inline constexpr Field448 add_q(const Field448& a) noexcept {
    return Field::add_q(a);
}

inline constexpr Field448 add(const Field448& a, const Field448& b) noexcept {
    return Field::add(a, b);
}

inline constexpr Field448 sub(const Field448& a, const Field448& b) noexcept {
    return Field::sub(a, b);
}

inline constexpr Field448 mont_mul(const Field448& a, const Field448& b) noexcept {
    return Field::mont_mul(a, b);
}

inline constexpr Field448 to_mont(const Field448& a) noexcept {
    return Field::to_mont(a);
}

inline constexpr Field448 from_mont(const Field448& a_mont) noexcept {
    return Field::from_mont(a_mont);
}

inline constexpr Field448 mul(const Field448& a, const Field448& b) noexcept {
    return Field::mul(a, b);
}

inline constexpr Field448 pow(const Field448& base, uint64_t exp) noexcept {
    return Field::pow(base, exp);
}

inline constexpr Field448 pow(const Field448& base, const Field448& exp) noexcept {
    return Field::pow(base, exp);
}

inline constexpr Field448 inv(const Field448& a) noexcept {
    return Field::inv(a);
}

inline constexpr Field448 root_of_unity(uint64_t n) noexcept {
    return Field::root_of_unity(n);
}

} // namespace llv::engine::proth448
