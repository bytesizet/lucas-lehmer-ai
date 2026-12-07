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

PreflightResult validate_and_size(uint64_t p) {
    PreflightResult res;
    if (p <= 2) {
        res.error = "Exponent p must be greater than 2 (got " + std::to_string(p) + ")";
        return res;
    }
    if (!is_prime_u64(p)) {
        res.error = "Exponent p = " + std::to_string(p) + " is composite; Mersenne exponent must be prime";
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
        res.params = NttParams{p, b, L, N, R, C};
        return res;
    }

    res.error = "Exponent p = " + std::to_string(p) + " exceeds Goldilocks NTT capacity";
    return res;
}

} // namespace llv::preflight
