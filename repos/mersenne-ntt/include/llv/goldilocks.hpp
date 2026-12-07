#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace llv {

/// Goldilocks prime: q = 2^64 - 2^32 + 1
inline constexpr uint64_t GOLDILOCKS_Q = 0xFFFFFFFF00000001ULL;
/// Primitive root modulo q
inline constexpr uint64_t GOLDILOCKS_G = 7ULL;
/// 2^32 - 1 (used in fast modular reduction since 2^64 == 2^32 - 1 mod q)
inline constexpr uint64_t GOLDILOCKS_EPS = 0xFFFFFFFFULL;

/// Modular addition in F_q. Assumes a, b in [0, q).
inline constexpr uint64_t add_mod(uint64_t a, uint64_t b) noexcept {
    uint64_t s = a + b;
    if (s < a || s >= GOLDILOCKS_Q) {
        s -= GOLDILOCKS_Q;
    }
    return s;
}

/// Modular subtraction in F_q. Assumes a, b in [0, q).
inline constexpr uint64_t sub_mod(uint64_t a, uint64_t b) noexcept {
    return (a >= b) ? (a - b) : (GOLDILOCKS_Q - (b - a));
}

/// Modular multiplication in F_q using Goldilocks reduction:
/// 2^64 == 2^32 - 1 (mod q), 2^96 == -1 (mod q).
inline uint64_t mul_mod(uint64_t a, uint64_t b) noexcept {
#if defined(__SIZEOF_INT128__)
    __extension__ unsigned __int128 prod = static_cast<unsigned __int128>(a) * b;
    uint64_t x_lo = static_cast<uint64_t>(prod);
    uint64_t hi = static_cast<uint64_t>(prod >> 64);
#elif defined(_MSC_VER) && defined(_M_X64)
    uint64_t hi = 0;
    uint64_t x_lo = _umul128(a, b, &hi);
#else
    uint64_t a_lo = static_cast<uint32_t>(a);
    uint64_t a_hi = a >> 32;
    uint64_t b_lo = static_cast<uint32_t>(b);
    uint64_t b_hi = b >> 32;
    uint64_t p00 = a_lo * b_lo;
    uint64_t p01 = a_lo * b_hi;
    uint64_t p10 = a_hi * b_lo;
    uint64_t p11 = a_hi * b_hi;
    uint64_t mid = (p00 >> 32) + static_cast<uint32_t>(p01) + static_cast<uint32_t>(p10);
    uint64_t x_lo = (p00 & 0xFFFFFFFFULL) | (mid << 32);
    uint64_t hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
#endif
    uint64_t x_mid = hi & 0xFFFFFFFFULL;
    uint64_t x_hi = hi >> 32;

    uint64_t t0 = x_lo - x_hi;
    if (x_lo < x_hi) {
        // Borrow from 2^64: add q mod 2^64, which is -(2^32 - 1)
        t0 -= GOLDILOCKS_EPS;
    }
    if (t0 >= GOLDILOCKS_Q) {
        t0 -= GOLDILOCKS_Q;
    }

    // (x_mid << 32) - x_mid = x_mid * (2^32 - 1), strictly < q since x_mid < 2^32
    uint64_t t1 = (x_mid << 32) - x_mid;
    return add_mod(t0, t1);
}

/// Modular exponentiation: base^exp mod q.
inline uint64_t pow_mod(uint64_t base, uint64_t exp) noexcept {
    uint64_t res = 1;
    base %= GOLDILOCKS_Q;
    while (exp > 0) {
        if (exp & 1ULL) {
            res = mul_mod(res, base);
        }
        base = mul_mod(base, base);
        exp >>= 1;
    }
    return res;
}

/// Modular inverse in F_q via Fermat's little theorem: a^(q-2) mod q.
inline uint64_t inv_mod(uint64_t a) noexcept {
    return pow_mod(a, GOLDILOCKS_Q - 2ULL);
}

/// CPU SIMD capability level for Goldilocks vector kernels.
enum class SimdLevel {
    Scalar,
    Avx2,
    Avx512
};

/// Detect highest supported SIMD level at runtime.
SimdLevel detect_simd_level() noexcept;
const char* simd_level_name(SimdLevel level) noexcept;

/// Pointwise squaring: buf[i] = buf[i]^2 mod q for i in [0, n).
void pointwise_square_mod(uint64_t* buf, size_t n, SimdLevel level) noexcept;

/// Scale array: buf[i] = buf[i] * scale mod q for i in [0, n).
void scale_mod(uint64_t* buf, size_t n, uint64_t scale, SimdLevel level) noexcept;

} // namespace llv
