#pragma once

#include <cstdint>

namespace llv::engine::goldilocks {

inline constexpr uint64_t Q = 0xFFFFFFFF00000001ULL;       // 2^64 - 2^32 + 1
inline constexpr uint64_t EPSILON = 0xFFFFFFFFULL;         // 2^32 - 1
inline constexpr uint64_t PRIMITIVE_ROOT = 7ULL;           // Primitive root mod Q
inline constexpr uint64_t ROOT_2_32 = 0x185629DCDA58878CULL; // 7^((Q-1)/2^32) mod Q

__extension__ using uint128_t = unsigned __int128;

inline constexpr uint64_t add(uint64_t a, uint64_t b) noexcept {
    const uint64_t sum = a + b;
    const bool overflow = sum < a;
    uint64_t res = sum + (overflow ? EPSILON : 0ULL);
    if (res < sum) {
        res += EPSILON;
    }
    if (res >= Q) {
        res -= Q;
    }
    return res;
}

inline constexpr uint64_t sub(uint64_t a, uint64_t b) noexcept {
    const uint64_t diff = a - b;
    const bool underflow = a < b;
    uint64_t res = diff - (underflow ? EPSILON : 0ULL);
    if (underflow && res > diff) {
        res -= EPSILON;
    }
    if (res >= Q) {
        res -= Q;
    }
    return res;
}

/// Reduce a 128-bit value x < Q^2 modulo Q = 2^64 - 2^32 + 1.
inline constexpr uint64_t reduce128(uint128_t x) noexcept {
    const uint64_t x0 = static_cast<uint64_t>(x);
    const uint64_t x_hi = static_cast<uint64_t>(x >> 64);
    const uint64_t x1 = x_hi & EPSILON;
    const uint64_t x2 = x_hi >> 32;

    uint64_t diff = x0 - x2;
    if (x0 < x2) {
        diff -= EPSILON;
    }

    const uint64_t prod = (x1 << 32) - x1; // x1 * (2^32 - 1) < Q
    uint64_t res = diff + prod;
    if (res < diff) {
        res += EPSILON;
    }
    if (res >= Q) {
        res -= Q;
    }
    return res;
}

inline constexpr uint64_t mul(uint64_t a, uint64_t b) noexcept {
    return reduce128(static_cast<uint128_t>(a) * static_cast<uint128_t>(b));
}

inline constexpr uint64_t pow(uint64_t base, uint64_t exp) noexcept {
    uint64_t res = 1ULL;
    if (base >= Q) {
        base %= Q;
    }
    while (exp > 0) {
        if (exp & 1ULL) {
            res = mul(res, base);
        }
        base = mul(base, base);
        exp >>= 1;
    }
    return res;
}

inline constexpr uint64_t inv(uint64_t a) noexcept {
    return pow(a, Q - 2ULL);
}

/// Return primitive n-th root of unity mod Q, where n is a power of 2 <= 2^32.
inline constexpr uint64_t root_of_unity(uint64_t n) noexcept {
    // ROOT_2_32 is 7^((Q-1)/2^32) mod Q.
    // Let's compute 7^((Q-1)/n) mod Q directly or by squaring ROOT_2_32.
    const uint64_t exp = (Q - 1ULL) / n;
    return pow(PRIMITIVE_ROOT, exp);
}

} // namespace llv::engine::goldilocks
