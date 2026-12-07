#include "preflight/preflight.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace llv::preflight {

namespace {

uint64_t mul_mod_u64(uint64_t a, uint64_t b, uint64_t mod) {
    return static_cast<uint64_t>((static_cast<unsigned __int128>(a) * b) % mod);
}

uint64_t pow_mod_u64(uint64_t base, uint64_t exp, uint64_t mod) {
    uint64_t result = 1;
    base %= mod;
    while (exp > 0) {
        if (exp & 1ULL) {
            result = mul_mod_u64(result, base, mod);
        }
        base = mul_mod_u64(base, base, mod);
        exp >>= 1;
    }
    return result;
}

bool check_composite(uint64_t n, uint64_t a, uint64_t d, int s) {
    uint64_t x = pow_mod_u64(a, d, n);
    if (x == 1 || x == n - 1) {
        return false;
    }
    for (int r = 1; r < s; ++r) {
        x = mul_mod_u64(x, x, n);
        if (x == n - 1) {
            return false;
        }
    }
    return true;
}

uint64_t next_pow2(uint64_t v) {
    if (v <= 1) {
        return 1;
    }
    return std::bit_ceil(v);
}

/// Check whether L * (2^b - 1)^2 < q = 25 * 2^448 + 1 using 512-bit arithmetic.
/// Assumes 1 <= b <= 216.
bool proth448_conv_fits(uint64_t L, uint32_t b) {
    // Compute m = 2^b - 1 in 4 x uint64_t (b <= 216 <= 256).
    std::array<uint64_t, 4> m{};
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t lo = i * 64;
        if (b <= lo) {
            m[i] = 0ULL;
        } else if (b >= lo + 64) {
            m[i] = ~0ULL;
        } else {
            m[i] = (1ULL << (b - lo)) - 1ULL;
        }
    }

    // Compute sq = m * m in 8 x uint64_t (at most 432 bits).
    std::array<uint64_t, 8> sq{};
    for (int i = 0; i < 4; ++i) {
        uint64_t carry = 0;
        for (int j = 0; j < 4; ++j) {
            const unsigned __int128 prod =
                static_cast<unsigned __int128>(m[i]) * m[j] + sq[i + j] + carry;
            sq[i + j] = static_cast<uint64_t>(prod);
            carry = static_cast<uint64_t>(prod >> 64);
        }
        sq[i + 4] += carry;
    }

    // Compute prod = L * sq in 8 x uint64_t, detecting overflow past 512 bits.
    std::array<uint64_t, 8> prod{};
    uint64_t carry = 0;
    for (int i = 0; i < 8; ++i) {
        const unsigned __int128 p =
            static_cast<unsigned __int128>(L) * sq[i] + carry;
        prod[i] = static_cast<uint64_t>(p);
        carry = static_cast<uint64_t>(p >> 64);
    }
    if (carry != 0ULL) {
        return false;
    }

    // Compare prod < q = {1, 0, 0, 0, 0, 0, 0, 25}.
    static constexpr std::array<uint64_t, 8> Q_WORDS = {
        1ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 25ULL
    };
    for (int i = 7; i >= 0; --i) {
        if (prod[i] < Q_WORDS[i]) return true;
        if (prod[i] > Q_WORDS[i]) return false;
    }
    return false; // equal -> not strictly less than q
}

} // namespace

bool is_prime_u64(uint64_t n) {
    if (n < 2) {
        return false;
    }
    if (n == 2 || n == 3) {
        return true;
    }
    if ((n & 1ULL) == 0 || (n % 3) == 0) {
        return false;
    }

    uint64_t d = n - 1;
    int s = std::countr_zero(d);
    d >>= s;

    // Deterministic bases for all 64-bit unsigned integers (Sinclair 2011).
    static constexpr std::array<uint64_t, 7> bases = {
        2ULL, 325ULL, 9375ULL, 28178ULL, 450775ULL, 9780504ULL, 1795265022ULL
    };

    for (uint64_t a : bases) {
        if (a % n == 0) {
            continue;
        }
        if (check_composite(n, a, d, s)) {
            return false;
        }
    }
    return true;
}

PreflightResult validate_and_size(uint64_t p, FieldType field) {
    PreflightResult res;
    if (p <= 2) {
        res.error = "Exponent p must be greater than 2 (got " + std::to_string(p) + ")";
        return res;
    }
    if (!is_prime_u64(p)) {
        res.error = "Exponent p = " + std::to_string(p) + " is composite; Mersenne exponent must be prime";
        return res;
    }

    if (field == FieldType::Proth448) {
        const uint32_t max_b = static_cast<uint32_t>(std::min<uint64_t>(216ULL, p));
        for (uint32_t b = max_b; b >= 1; --b) {
            const uint64_t L = (p + b - 1) / b;
            if (!proth448_conv_fits(L, b)) {
                continue;
            }
            if (L > (1ULL << 62)) {
                continue;
            }
            const uint64_t N = next_pow2(2ULL * L);
            const int log2_n = std::countr_zero(N);
            const uint64_t R = 1ULL << (log2_n / 2);
            const uint64_t C = N / R;

            res.ok = true;
            res.params = NttParams{p, b, L, N, R, C, FieldType::Proth448};
            return res;
        }
        res.error = "Exponent p = " + std::to_string(p) + " exceeds Proth448 NTT capacity";
        return res;
    }

    const uint32_t max_b = static_cast<uint32_t>(std::min<uint64_t>(18ULL, p));
    const unsigned __int128 q128 = GOLDILOCKS_Q;

    for (uint32_t b = max_b; b >= 1; --b) {
        const uint64_t L = (p + b - 1) / b;
        const uint64_t max_limb = (1ULL << b) - 1ULL;
        const unsigned __int128 max_conv =
            static_cast<unsigned __int128>(L) *
            static_cast<unsigned __int128>(max_limb) *
            static_cast<unsigned __int128>(max_limb);

        if (max_conv >= q128) {
            continue;
        }

        // Need N >= 2*L and N a power of 2, and N <= 2^32 (Goldilocks 2-adicity).
        if (L > (1ULL << 31)) {
            continue;
        }
        const uint64_t N = next_pow2(2ULL * L);
        if (N > (1ULL << 32)) {
            continue;
        }

        const int log2_n = std::countr_zero(N);
        const uint64_t R = 1ULL << (log2_n / 2);
        const uint64_t C = N / R;

        res.ok = true;
        res.params = NttParams{p, b, L, N, R, C, FieldType::Goldilocks};
        return res;
    }

    res.error = "Exponent p = " + std::to_string(p) + " exceeds Goldilocks NTT capacity";
    return res;
}

} // namespace llv::preflight
