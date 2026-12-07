#pragma once

#include <cstdint>
#include <array>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace llv {

inline uint64_t mul_mod64(uint64_t a, uint64_t b, uint64_t mod) {
#if defined(__SIZEOF_INT128__)
    return static_cast<uint64_t>((static_cast<unsigned __int128>(a) * b) % mod);
#elif defined(_MSC_VER) && defined(_M_X64)
    uint64_t hi = 0;
    uint64_t lo = _umul128(a, b, &hi);
    uint64_t rem = 0;
    _udiv128(hi % mod, lo, mod, &rem);
    return rem;
#else
    uint64_t res = 0;
    a %= mod;
    while (b > 0) {
        if (b & 1) {
            uint64_t sum = res + a;
            res = (sum >= mod || sum < res) ? (sum - mod) : sum;
        }
        b >>= 1;
        if (b > 0) {
            uint64_t dbl = a + a;
            a = (dbl >= mod || dbl < a) ? (dbl - mod) : dbl;
        }
    }
    return res;
#endif
}

inline uint64_t pow_mod64(uint64_t base, uint64_t exp, uint64_t mod) {
    uint64_t result = 1;
    base %= mod;
    while (exp > 0) {
        if (exp & 1) {
            result = mul_mod64(result, base, mod);
        }
        base = mul_mod64(base, base, mod);
        exp >>= 1;
    }
    return result;
}

/// Deterministic 64-bit Miller-Rabin primality test.
inline bool is_prime_u64(uint64_t n) {
    if (n < 2) return false;
    if (n == 2 || n == 3) return true;
    if ((n & 1) == 0) return false;

    uint64_t d = n - 1;
    unsigned s = 0;
    while ((d & 1) == 0) {
        d >>= 1;
        ++s;
    }

    static constexpr std::array<uint64_t, 7> bases = {
        2ULL, 325ULL, 9375ULL, 28178ULL, 450775ULL, 9780504ULL, 1795265022ULL
    };

    for (uint64_t a : bases) {
        if (a % n == 0) continue;
        uint64_t x = pow_mod64(a, d, n);
        if (x == 1 || x == n - 1) continue;
        bool composite = true;
        for (unsigned r = 1; r < s; ++r) {
            x = mul_mod64(x, x, n);
            if (x == n - 1) {
                composite = false;
                break;
            }
        }
        if (composite) return false;
    }
    return true;
}

inline bool is_power_of_two(uint64_t x) {
    return x != 0 && (x & (x - 1)) == 0;
}

/// Auto-select smallest power-of-2 N >= 16 satisfying log2(N) + 2 * ceil(p / N) <= 48.
inline uint64_t select_fft_len(uint64_t p) {
    uint64_t n = 16;
    unsigned log2_n = 4;
    while (log2_n < 48) {
        uint64_t max_bits_per_limb = (p + n - 1) / n;
        if (static_cast<uint64_t>(log2_n) + 2ULL * max_bits_per_limb <= 48ULL) {
            return n;
        }
        n <<= 1;
        ++log2_n;
    }
    return 0;
}

inline bool validate_exponent(uint64_t p) {
    return p > 2 && is_prime_u64(p);
}

} // namespace llv
