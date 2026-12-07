#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>

namespace llv {

/// Modular multiplication modulo an arbitrary 64-bit modulus m.
inline uint64_t mul_mod_u64(uint64_t a, uint64_t b, uint64_t m) noexcept {
#if defined(__SIZEOF_INT128__)
    __extension__ unsigned __int128 prod = static_cast<unsigned __int128>(a) * b;
    return static_cast<uint64_t>(prod % m);
#else
    uint64_t res = 0;
    a %= m;
    while (b > 0) {
        if (b & 1ULL) {
            uint64_t sum = res + a;
            if (sum < res || sum >= m) {
                sum -= m;
            }
            res = sum;
        }
        uint64_t dbl = a + a;
        if (dbl < a || dbl >= m) {
            dbl -= m;
        }
        a = dbl;
        b >>= 1;
    }
    return res;
#endif
}

inline uint64_t pow_mod_u64(uint64_t base, uint64_t exp, uint64_t m) noexcept {
    uint64_t res = 1 % m;
    base %= m;
    while (exp > 0) {
        if (exp & 1ULL) {
            res = mul_mod_u64(res, base, m);
        }
        base = mul_mod_u64(base, base, m);
        exp >>= 1;
    }
    return res;
}

/// Deterministic 64-bit Miller-Rabin primality test using bases
/// {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37}.
inline bool is_prime_u64(uint64_t n) noexcept {
    if (n < 2) return false;
    if (n == 2 || n == 3) return true;
    if ((n & 1ULL) == 0) return false;

    static constexpr uint64_t bases[] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    for (uint64_t a : bases) {
        if (n == a) return true;
        if (n % a == 0) return false;
    }

    uint64_t d = n - 1;
    unsigned s = 0;
    while ((d & 1ULL) == 0) {
        d >>= 1;
        ++s;
    }

    for (uint64_t a : bases) {
        if (a >= n) break;
        uint64_t x = pow_mod_u64(a, d, n);
        if (x == 1 || x == n - 1) continue;
        bool composite = true;
        for (unsigned r = 1; r < s; ++r) {
            x = mul_mod_u64(x, x, n);
            if (x == n - 1) {
                composite = false;
                break;
            }
        }
        if (composite) return false;
    }
    return true;
}

struct NttParams {
    uint64_t p = 0;
    uint32_t b = 0;
    uint64_t L = 0;
    uint64_t N = 0;
    uint64_t R = 0;
    uint64_t C = 0;
};

/// Check whether L * (2^b - 1)^2 < limit without overflow.
inline bool check_conv_bound(uint64_t L, uint32_t b, uint64_t limit) noexcept {
    if (b == 0 || b > 31 || L == 0) return false;
    uint64_t max_limb = (1ULL << b) - 1ULL;
    uint64_t sq = max_limb * max_limb;
    return L <= (limit - 1ULL) / sq;
}

/// Select optimal NTT parameters for exponent p (with optional override for b).
/// Auto-selection chooses the largest b in {20..12} satisfying L * (2^b - 1)^2 < 2^60
/// (strictly < q with 16x safety margin, yielding b=18, N=2^24 for p=10^8).
inline NttParams select_ntt_params(uint64_t p, std::optional<uint32_t> limb_bits_override = std::nullopt) {
    if (p < 3) {
        throw std::invalid_argument("Exponent p must be >= 3");
    }

    constexpr uint64_t GOLDILOCKS_Q_VAL = 0xFFFFFFFF00000001ULL;
    constexpr uint64_t AUTO_LIMIT = (1ULL << 60);

    uint32_t chosen_b = 0;
    if (limb_bits_override.has_value()) {
        uint32_t b = *limb_bits_override;
        if (b < 8 || b > 24) {
            throw std::invalid_argument("--limb-bits must be between 8 and 24");
        }
        uint64_t L = (p + b - 1) / b;
        if (!check_conv_bound(L, b, GOLDILOCKS_Q_VAL)) {
            throw std::invalid_argument("Specified --limb-bits causes modular wrap in Goldilocks convolution");
        }
        chosen_b = b;
    } else {
        for (uint32_t b = 20; b >= 12; --b) {
            uint64_t L = (p + b - 1) / b;
            if (check_conv_bound(L, b, AUTO_LIMIT)) {
                chosen_b = b;
                break;
            }
        }
        if (chosen_b == 0) {
            throw std::invalid_argument("Exponent p is too large for base-2^b Goldilocks NTT");
        }
    }

    uint64_t L = (p + chosen_b - 1) / chosen_b;
    uint64_t min_n = 2 * L;
    uint32_t log2_n = 0;
    uint64_t N = 1;
    while (N < min_n) {
        N <<= 1;
        ++log2_n;
    }
    if (log2_n > 32) {
        throw std::invalid_argument("Required NTT length exceeds 2^32 Goldilocks limit");
    }

    uint32_t log2_r = log2_n / 2;
    uint64_t R = 1ULL << log2_r;
    uint64_t C = N / R;

    return NttParams{p, chosen_b, L, N, R, C};
}

} // namespace llv
