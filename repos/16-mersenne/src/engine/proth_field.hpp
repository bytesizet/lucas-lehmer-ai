#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

namespace llv::engine {

/// Parameterized sparse Proth prime finite field F_q for q = K * 2^N_POW + 1.
/// Requires K * 2^(N_POW % 64) < 2^63 so that 2 * q < R = 2^(64 * WORDS)
/// and CIOS Montgomery reduction uses a single multiply by TOP_K per outer iteration.
template <uint64_t K, uint32_t N_POW, uint64_t PRIMITIVE_ROOT_VAL>
struct ProthField {
    static constexpr uint64_t K_VAL = K;
    static constexpr uint32_t N_BITS = N_POW;
    static constexpr size_t TOP_WORD_IDX = N_POW / 64U;
    static constexpr uint32_t TOP_BIT_SHIFT = N_POW % 64U;
    static constexpr size_t WORDS = TOP_WORD_IDX + 1U;

    static_assert(K >= 1ULL, "K must be positive");
    static_assert(N_POW >= 64U, "N_POW must be at least 64");
    static_assert(K <= ((UINT64_MAX >> 1) >> TOP_BIT_SHIFT),
                  "K * 2^(N_POW % 64) must be < 2^63 for single-word TOP_K and 2*q < R");

    static constexpr uint64_t TOP_K = K << TOP_BIT_SHIFT;
    static constexpr uint32_t MAX_LIMB_BITS = (N_POW + static_cast<uint32_t>(std::bit_width(K))) / 2U;

    /// Cache-line aligned element of F_q.
    struct alignas(64) Element {
        uint64_t w[WORDS];

        constexpr bool operator==(const Element& o) const noexcept {
            for (size_t i = 0; i < WORDS; ++i) {
                if (w[i] != o.w[i]) return false;
            }
            return true;
        }

        constexpr bool operator!=(const Element& o) const noexcept {
            return !(*this == o);
        }
    };

    static_assert(alignof(Element) == 64, "Element must be 64-byte aligned");

    __extension__ using uint128_t = unsigned __int128;

    static constexpr Element make_zero() noexcept {
        return Element{};
    }

    static constexpr Element make_one() noexcept {
        Element e{};
        e.w[0] = 1ULL;
        return e;
    }

    static constexpr Element make_q() noexcept {
        Element e{};
        e.w[0] = 1ULL;
        e.w[WORDS - 1] = TOP_K;
        return e;
    }

    static constexpr Element make_q_minus_1() noexcept {
        Element e{};
        e.w[WORDS - 1] = TOP_K;
        return e;
    }

    static constexpr Element make_q_minus_2() noexcept {
        Element e{};
        for (size_t i = 0; i + 1 < WORDS; ++i) {
            e.w[i] = 0xFFFFFFFFFFFFFFFFULL;
        }
        e.w[WORDS - 1] = TOP_K - 1ULL;
        return e;
    }

    static constexpr Element make_primitive_root() noexcept {
        Element e{};
        e.w[0] = PRIMITIVE_ROOT_VAL;
        return e;
    }

    static constexpr Element ZERO = make_zero();
    static constexpr Element ONE = make_one();
    static constexpr Element Q = make_q();
    static constexpr Element Q_MINUS_1 = make_q_minus_1();
    static constexpr Element Q_MINUS_2 = make_q_minus_2();
    static constexpr Element PRIMITIVE_ROOT = make_primitive_root();

    static constexpr int cmp(const Element& a, const Element& b) noexcept {
        for (size_t i = WORDS; i-- > 0;) {
            if (a.w[i] < b.w[i]) return -1;
            if (a.w[i] > b.w[i]) return 1;
        }
        return 0;
    }

    static constexpr bool is_zero(const Element& a) noexcept {
        uint64_t acc = 0ULL;
        for (size_t i = 0; i < WORDS; ++i) {
            acc |= a.w[i];
        }
        return acc == 0ULL;
    }

    static constexpr bool gte_q(const Element& a) noexcept {
        if (a.w[WORDS - 1] != TOP_K) return a.w[WORDS - 1] > TOP_K;
        uint64_t mid = 0ULL;
        for (size_t i = 1; i + 1 < WORDS; ++i) {
            mid |= a.w[i];
        }
        if (mid != 0ULL) return true;
        return a.w[0] >= 1ULL;
    }

    static constexpr Element sub_q(const Element& a) noexcept {
        Element res{};
        uint64_t borrow = 0;
        for (size_t i = 0; i < WORDS; ++i) {
            const uint64_t bi = Q.w[i] + borrow;
            const bool b1 = (bi < borrow);
            const bool b2 = (a.w[i] < bi);
            res.w[i] = a.w[i] - bi;
            borrow = (b1 || b2) ? 1ULL : 0ULL;
        }
        return res;
    }

    static constexpr Element add_q(const Element& a) noexcept {
        Element res{};
        uint64_t carry = 0;
        for (size_t i = 0; i < WORDS; ++i) {
            const uint128_t s = static_cast<uint128_t>(a.w[i]) + Q.w[i] + carry;
            res.w[i] = static_cast<uint64_t>(s);
            carry = static_cast<uint64_t>(s >> 64);
        }
        return res;
    }

    /// Modular addition: (a + b) mod q, assuming a, b < q.
    static constexpr Element add(const Element& a, const Element& b) noexcept {
        Element res{};
        uint64_t carry = 0;
        for (size_t i = 0; i < WORDS; ++i) {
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
    static constexpr Element sub(const Element& a, const Element& b) noexcept {
        Element res{};
        uint64_t borrow = 0;
        for (size_t i = 0; i < WORDS; ++i) {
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

    /// CIOS Montgomery multiplication: (a * b * R^{-1}) mod q where R = 2^(64 * WORDS).
    /// Assumes a, b < q. Exploits q[0] = 1, q[1..WORDS-2] = 0, q[WORDS-1] = TOP_K.
    static constexpr Element mont_mul(const Element& a, const Element& b) noexcept {
        uint64_t t[WORDS + 1] = {};

        for (size_t i = 0; i < WORDS; ++i) {
            const uint64_t bi = b.w[i];
            uint64_t carry = 0;
            for (size_t j = 0; j < WORDS; ++j) {
                const uint128_t p = static_cast<uint128_t>(a.w[j]) * bi + t[j] + carry;
                t[j] = static_cast<uint64_t>(p);
                carry = static_cast<uint64_t>(p >> 64);
            }
            const uint128_t s_top = static_cast<uint128_t>(t[WORDS]) + carry;
            t[WORDS] = static_cast<uint64_t>(s_top);

            // Montgomery reduction: m = (-t[0]) mod 2^64
            const uint64_t m = 0ULL - t[0];
            uint64_t c = (t[0] != 0ULL) ? 1ULL : 0ULL;

            for (size_t j = 1; j + 1 < WORDS; ++j) {
                const uint128_t s = static_cast<uint128_t>(t[j]) + c;
                t[j - 1] = static_cast<uint64_t>(s);
                c = static_cast<uint64_t>(s >> 64);
            }

            const uint128_t p_last = static_cast<uint128_t>(m) * TOP_K + t[WORDS - 1] + c;
            t[WORDS - 2] = static_cast<uint64_t>(p_last);
            c = static_cast<uint64_t>(p_last >> 64);

            const uint128_t p_top = static_cast<uint128_t>(t[WORDS]) + c;
            t[WORDS - 1] = static_cast<uint64_t>(p_top);
            t[WORDS] = static_cast<uint64_t>(p_top >> 64);
        }

        Element res{};
        for (size_t i = 0; i < WORDS; ++i) {
            res.w[i] = t[i];
        }
        if (gte_q(res)) {
            res = sub_q(res);
        }
        return res;
    }

    static constexpr Element compute_r_mod_q() noexcept {
        Element r{};
        r.w[WORDS - 1] = 1ULL;
        for (int i = 0; i < 64; ++i) {
            r = add(r, r);
        }
        return r;
    }

    static constexpr Element compute_r2_mod_q() noexcept {
        Element r = compute_r_mod_q();
        for (size_t i = 0; i < WORDS * 64U; ++i) {
            r = add(r, r);
        }
        return r;
    }

    static constexpr Element R_MOD_Q = compute_r_mod_q();
    static constexpr Element R2_MOD_Q = compute_r2_mod_q();

    /// Convert standard integer a < q into Montgomery form: (a * R) mod q.
    static constexpr Element to_mont(const Element& a) noexcept {
        return mont_mul(a, R2_MOD_Q);
    }

    /// Convert Montgomery form a_mont into standard integer: (a_mont * R^{-1}) mod q.
    static constexpr Element from_mont(const Element& a_mont) noexcept {
        return mont_mul(a_mont, ONE);
    }

    /// Standard modular multiplication: (a * b) mod q, for a, b < q.
    static constexpr Element mul(const Element& a, const Element& b) noexcept {
        return mont_mul(to_mont(a), b);
    }

    /// Modular exponentiation: base^exp mod q (standard representation).
    static constexpr Element pow(const Element& base, uint64_t exp) noexcept {
        Element res = R_MOD_Q; // 1 in Montgomery form
        Element b = to_mont(base);
        while (exp > 0) {
            if (exp & 1ULL) {
                res = mont_mul(res, b);
            }
            b = mont_mul(b, b);
            exp >>= 1;
        }
        return from_mont(res);
    }

    /// Modular exponentiation with multi-word exponent: base^exp mod q (standard representation).
    static constexpr Element pow(const Element& base, const Element& exp) noexcept {
        Element res = R_MOD_Q; // 1 in Montgomery form
        Element b = to_mont(base);
        int top = static_cast<int>(WORDS) - 1;
        while (top >= 0 && exp.w[top] == 0ULL) {
            --top;
        }
        if (top < 0) {
            return ONE;
        }
        for (int wi = 0; wi <= top; ++wi) {
            uint64_t w = exp.w[wi];
            const int bits = (wi < top) ? 64 : std::bit_width(w);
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
    static constexpr Element inv(const Element& a) noexcept {
        return pow(a, Q_MINUS_2);
    }

    /// Return primitive n-th root of unity mod q, where n is a power of 2 <= 2^N_POW.
    static constexpr Element root_of_unity(uint64_t n) noexcept {
        const uint32_t k = static_cast<uint32_t>(std::countr_zero(n));
        const uint32_t shift = N_POW - k;
        const size_t word_idx = shift / 64U;
        const uint32_t bit_off = shift % 64U;

        Element exp = ZERO;
        exp.w[word_idx] = K << bit_off;
        if (bit_off > 0 && (K >> (64U - bit_off)) != 0ULL && word_idx + 1U < WORDS) {
            exp.w[word_idx + 1U] = K >> (64U - bit_off);
        }
        return pow(PRIMITIVE_ROOT, exp);
    }
};

using Proth448 = ProthField<25ULL, 448U, 3ULL>;
static_assert(sizeof(Proth448::Element) == 64, "Proth448::Element must be 64 bytes");

using Proth832 = ProthField<123ULL, 832U, 13ULL>;
static_assert(Proth832::WORDS == 14, "Proth832 must have 14 uint64_t words");
static_assert(sizeof(Proth832::Element) == 128, "Proth832::Element must be 128 bytes");

} // namespace llv::engine
