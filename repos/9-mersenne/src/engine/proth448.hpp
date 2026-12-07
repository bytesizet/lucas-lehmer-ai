#pragma once

#include <cstddef>
#include <cstdint>

namespace llv::engine::proth448 {

/// 64-byte (512-bit, cache-line aligned) element of F_q for q = 25 * 2^448 + 1.
struct alignas(64) Field448 {
    uint64_t w[8];

    constexpr bool operator==(const Field448& o) const noexcept {
        for (int i = 0; i < 8; ++i) {
            if (w[i] != o.w[i]) return false;
        }
        return true;
    }

    constexpr bool operator!=(const Field448& o) const noexcept {
        return !(*this == o);
    }
};

static_assert(sizeof(Field448) == 64, "Field448 must be 64 bytes");
static_assert(alignof(Field448) == 64, "Field448 must be 64-byte aligned");

inline constexpr Field448 ZERO{{0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL}};
inline constexpr Field448 ONE{{1ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL}};
inline constexpr Field448 Q{{1ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 25ULL}};
inline constexpr Field448 Q_MINUS_1{{0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 25ULL}};
inline constexpr Field448 Q_MINUS_2{{
    0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL,
    0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL,
    0xFFFFFFFFFFFFFFFFULL, 24ULL
}};

__extension__ using uint128_t = unsigned __int128;

inline constexpr int cmp(const Field448& a, const Field448& b) noexcept {
    for (int i = 7; i >= 0; --i) {
        if (a.w[i] < b.w[i]) return -1;
        if (a.w[i] > b.w[i]) return 1;
    }
    return 0;
}

inline constexpr bool is_zero(const Field448& a) noexcept {
    return (a.w[0] | a.w[1] | a.w[2] | a.w[3] |
            a.w[4] | a.w[5] | a.w[6] | a.w[7]) == 0ULL;
}

inline constexpr bool gte_q(const Field448& a) noexcept {
    if (a.w[7] != 25ULL) return a.w[7] > 25ULL;
    if ((a.w[1] | a.w[2] | a.w[3] | a.w[4] | a.w[5] | a.w[6]) != 0ULL) return true;
    return a.w[0] >= 1ULL;
}

inline constexpr Field448 sub_q(const Field448& a) noexcept {
    Field448 res{};
    uint64_t borrow = 0;
    for (int i = 0; i < 8; ++i) {
        const uint64_t bi = Q.w[i] + borrow;
        const bool b1 = (bi < borrow);
        const bool b2 = (a.w[i] < bi);
        res.w[i] = a.w[i] - bi;
        borrow = (b1 || b2) ? 1ULL : 0ULL;
    }
    return res;
}

inline constexpr Field448 add_q(const Field448& a) noexcept {
    Field448 res{};
    uint64_t carry = 0;
    for (int i = 0; i < 8; ++i) {
        const uint128_t s = static_cast<uint128_t>(a.w[i]) + Q.w[i] + carry;
        res.w[i] = static_cast<uint64_t>(s);
        carry = static_cast<uint64_t>(s >> 64);
    }
    return res;
}

/// Modular addition: (a + b) mod q, assuming a, b < q.
inline constexpr Field448 add(const Field448& a, const Field448& b) noexcept {
    Field448 res{};
    uint64_t carry = 0;
    for (int i = 0; i < 8; ++i) {
        const uint128_t s = static_cast<uint128_t>(a.w[i]) + b.w[i] + carry;
        res.w[i] = static_cast<uint64_t>(s);
        carry = static_cast<uint64_t>(s >> 64);
    }
    if (gte_q(res)) {
        res = sub_q(res);
    }
    return res;
}

/// Modular subtraction: (a - b) mod q, assuming a, b < q.
inline constexpr Field448 sub(const Field448& a, const Field448& b) noexcept {
    Field448 res{};
    uint64_t borrow = 0;
    for (int i = 0; i < 8; ++i) {
        const uint64_t bi = b.w[i] + borrow;
        const bool b1 = (bi < borrow);
        const bool b2 = (a.w[i] < bi);
        res.w[i] = a.w[i] - bi;
        borrow = (b1 || b2) ? 1ULL : 0ULL;
    }
    if (borrow) {
        res = add_q(res);
    }
    return res;
}

/// CIOS Montgomery multiplication: (a * b * R^{-1}) mod q where R = 2^512.
/// Assumes a, b < q. Exploits q = 25 * 2^448 + 1:
///   -q^{-1} mod 2^64 = -1, and q[0] = 1, q[1..6] = 0, q[7] = 25.
inline constexpr Field448 mont_mul(const Field448& a, const Field448& b) noexcept {
    uint64_t t[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};

    for (int i = 0; i < 8; ++i) {
        const uint64_t bi = b.w[i];
        uint64_t carry = 0;
        for (int j = 0; j < 8; ++j) {
            const uint128_t p = static_cast<uint128_t>(a.w[j]) * bi + t[j] + carry;
            t[j] = static_cast<uint64_t>(p);
            carry = static_cast<uint64_t>(p >> 64);
        }
        const uint128_t s8 = static_cast<uint128_t>(t[8]) + carry;
        t[8] = static_cast<uint64_t>(s8);

        // Montgomery reduction: m = (-t[0]) mod 2^64
        const uint64_t m = 0ULL - t[0];
        uint64_t c = (t[0] != 0ULL) ? 1ULL : 0ULL;

        for (int j = 1; j < 7; ++j) {
            const uint128_t s = static_cast<uint128_t>(t[j]) + c;
            t[j - 1] = static_cast<uint64_t>(s);
            c = static_cast<uint64_t>(s >> 64);
        }

        const uint128_t p7 = static_cast<uint128_t>(m) * 25ULL + t[7] + c;
        t[6] = static_cast<uint64_t>(p7);
        c = static_cast<uint64_t>(p7 >> 64);

        const uint128_t p8 = static_cast<uint128_t>(t[8]) + c;
        t[7] = static_cast<uint64_t>(p8);
        t[8] = static_cast<uint64_t>(p8 >> 64);
    }

    Field448 res{{t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7]}};
    if (gte_q(res)) {
        res = sub_q(res);
    }
    return res;
}

namespace detail {

inline constexpr Field448 compute_r_mod_q() noexcept {
    // 2^448 < q, so start with 2^448 and double 64 times mod q.
    Field448 r{{0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 1ULL}};
    for (int i = 0; i < 64; ++i) {
        r = add(r, r);
    }
    return r;
}

inline constexpr Field448 compute_r2_mod_q() noexcept {
    Field448 r = compute_r_mod_q();
    for (int i = 0; i < 512; ++i) {
        r = add(r, r);
    }
    return r;
}

} // namespace detail

inline constexpr Field448 R_MOD_Q = detail::compute_r_mod_q();
inline constexpr Field448 R2_MOD_Q = detail::compute_r2_mod_q();

/// Convert standard integer a < q into Montgomery form: (a * R) mod q.
inline constexpr Field448 to_mont(const Field448& a) noexcept {
    return mont_mul(a, R2_MOD_Q);
}

/// Convert Montgomery form a_mont into standard integer: (a_mont * R^{-1}) mod q.
inline constexpr Field448 from_mont(const Field448& a_mont) noexcept {
    return mont_mul(a_mont, ONE);
}

/// Standard modular multiplication: (a * b) mod q, for a, b < q.
inline constexpr Field448 mul(const Field448& a, const Field448& b) noexcept {
    return mont_mul(to_mont(a), b);
}

/// Modular exponentiation: base^exp mod q (standard representation).
inline constexpr Field448 pow(const Field448& base, uint64_t exp) noexcept {
    Field448 res = R_MOD_Q; // 1 in Montgomery form
    Field448 b = to_mont(base);
    while (exp > 0) {
        if (exp & 1ULL) {
            res = mont_mul(res, b);
        }
        b = mont_mul(b, b);
        exp >>= 1;
    }
    return from_mont(res);
}

/// Modular exponentiation with 512-bit exponent: base^exp mod q (standard representation).
inline constexpr Field448 pow(const Field448& base, const Field448& exp) noexcept {
    Field448 res = R_MOD_Q; // 1 in Montgomery form
    Field448 b = to_mont(base);
    // Find highest non-zero word
    int top = 7;
    while (top >= 0 && exp.w[top] == 0ULL) {
        --top;
    }
    if (top < 0) {
        return ONE;
    }
    for (int wi = 0; wi <= top; ++wi) {
        uint64_t w = exp.w[wi];
        const int bits = (wi < top) ? 64 : (64 - __builtin_clzll(w));
        for (int bit = 0; bit < bits; ++bit) {
            if (w & 1ULL) {
                res = mont_mul(res, b);
            }
            b = mont_mul(b, b);
            w >>= 1;
        }
    }
    return from_mont(res);
}

/// Modular inverse: a^(q - 2) mod q. Assumes a != 0.
inline constexpr Field448 inv(const Field448& a) noexcept {
    return pow(a, Q_MINUS_2);
}

/// Smallest primitive root modulo q = 25 * 2^448 + 1.
/// Note: 3^((q-1)/2) = -1 mod q and 3^((q-1)/5) != 1 mod q (verified in test_proth448).
inline constexpr Field448 PRIMITIVE_ROOT{{3ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL}};

/// Return primitive n-th root of unity mod q, where n is a power of 2 <= 2^448.
inline constexpr Field448 root_of_unity(uint64_t n) noexcept {
    // (q - 1) / n = (25 * 2^448) / n = 25 * 2^(448 - log2(n))
    const int k = __builtin_ctzll(n);
    const int shift = 448 - k;
    const int word_idx = shift / 64;
    const int bit_off = shift % 64;

    Field448 exp = ZERO;
    exp.w[word_idx] = 25ULL << bit_off;
    if (bit_off > 0 && (25ULL >> (64 - bit_off)) != 0ULL && word_idx + 1 < 8) {
        exp.w[word_idx + 1] = 25ULL >> (64 - bit_off);
    }
    return pow(PRIMITIVE_ROOT, exp);
}

} // namespace llv::engine::proth448
