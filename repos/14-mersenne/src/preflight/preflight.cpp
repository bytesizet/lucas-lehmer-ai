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

/// Check whether L * (2^b - 1)^2 < q using Words-word arithmetic (Words must be even).
template <size_t Words>
bool proth_conv_fits(uint64_t L, uint32_t b, const std::array<uint64_t, Words>& q_words) {
    constexpr size_t HalfWords = Words / 2;
    static_assert(HalfWords * 2 == Words, "Words must be even");

    // Compute m = 2^b - 1 in HalfWords x uint64_t.
    std::array<uint64_t, HalfWords> m{};
    for (uint32_t i = 0; i < HalfWords; ++i) {
        const uint32_t lo = i * 64U;
        if (b <= lo) {
            m[i] = 0ULL;
        } else if (b >= lo + 64U) {
            m[i] = ~0ULL;
        } else {
            m[i] = (1ULL << (b - lo)) - 1ULL;
        }
    }

    // Compute sq = m * m in Words x uint64_t.
    std::array<uint64_t, Words> sq{};
    for (size_t i = 0; i < HalfWords; ++i) {
        uint64_t carry = 0;
        for (size_t j = 0; j < HalfWords; ++j) {
            const unsigned __int128 prod =
                static_cast<unsigned __int128>(m[i]) * m[j] + sq[i + j] + carry;
            sq[i + j] = static_cast<uint64_t>(prod);
            carry = static_cast<uint64_t>(prod >> 64);
        }
        sq[i + HalfWords] += carry;
    }

    // Compute prod = L * sq in Words x uint64_t, detecting overflow past Words * 64 bits.
    std::array<uint64_t, Words> prod{};
    uint64_t carry = 0;
    for (size_t i = 0; i < Words; ++i) {
        const unsigned __int128 p =
            static_cast<unsigned __int128>(L) * sq[i] + carry;
        prod[i] = static_cast<uint64_t>(p);
        carry = static_cast<uint64_t>(p >> 64);
    }
    if (carry != 0ULL) {
        return false;
    }

    for (size_t i = Words; i-- > 0;) {
        if (prod[i] < q_words[i]) return true;
        if (prod[i] > q_words[i]) return false;
    }
    return false; // equal -> not strictly less than q
}

template <size_t Words>
PreflightResult size_proth(
    uint64_t p,
    FieldType field,
    MatrixMode mode,
    uint32_t max_limb_b,
    const std::array<uint64_t, Words>& q_words,
    const char* field_label) {
    PreflightResult res;
    const uint32_t max_b = static_cast<uint32_t>(std::min<uint64_t>(max_limb_b, p));
    for (uint32_t b = max_b; b >= 1; --b) {
        const uint64_t L = (p + b - 1) / b;
        if (!proth_conv_fits<Words>(L, b, q_words)) {
            continue;
        }
        if (L > (1ULL << 62)) {
            continue;
        }
        const uint64_t N = next_pow2(2ULL * L);
        const int log2_n = std::countr_zero(N);
        const uint64_t R = (mode == MatrixMode::OneD) ? 1ULL : (1ULL << (log2_n / 2));
        const uint64_t C = N / R;

        res.ok = true;
        res.params = NttParams{p, b, L, N, R, C, field};
        return res;
    }
    res.error = "Exponent p = " + std::to_string(p) + " exceeds " + field_label + " NTT capacity";
    return res;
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

PreflightResult validate_and_size(uint64_t p, FieldType field, MatrixMode mode) {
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
        static constexpr std::array<uint64_t, 8> Q_448 = {
            1ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 25ULL
        };
        return size_proth<8>(p, FieldType::Proth448, mode, 216U, Q_448, "Proth448");
    }

    if (field == FieldType::Proth832) {
        static constexpr std::array<uint64_t, 14> Q_832 = {
            1ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL,
            0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 123ULL
        };
        return size_proth<14>(p, FieldType::Proth832, mode, 411U, Q_832, "Proth832");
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
        const uint64_t R = (mode == MatrixMode::OneD) ? 1ULL : (1ULL << (log2_n / 2));
        const uint64_t C = N / R;

        res.ok = true;
        res.params = NttParams{p, b, L, N, R, C, FieldType::Goldilocks};
        return res;
    }

    res.error = "Exponent p = " + std::to_string(p) + " exceeds Goldilocks NTT capacity";
    return res;
}

} // namespace llv::preflight
