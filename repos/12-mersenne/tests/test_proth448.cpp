#include "engine/proth448.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <random>
#include <vector>

using namespace llv::engine::proth448;

namespace {

Field448 random_field(std::mt19937_64& rng) {
    Field448 f{};
    for (int i = 0; i < 7; ++i) {
        f.w[i] = rng();
    }
    f.w[7] = rng() % 25ULL; // < 25 * 2^448 < q
    return f;
}

} // namespace

int main() {
    // 1. Proth's theorem primality check for q = 25 * 2^448 + 1
    // (q - 1) / 2 = 25 * 2^447 = {0,0,0,0,0,0,25ULL << 63, 25ULL >> 1}
    Field448 exp_half = ZERO;
    exp_half.w[6] = 25ULL << 63; // bit 447
    exp_half.w[7] = 25ULL >> 1;  // 12
    LLV_CHECK(pow(PRIMITIVE_ROOT, exp_half) == Q_MINUS_1);

    // Also verify 3^((q-1)/5) != 1 mod q, proving 3 is a primitive root mod q
    // (q - 1) / 5 = 5 * 2^448
    Field448 exp_fifth = ZERO;
    exp_fifth.w[7] = 5ULL;
    LLV_CHECK(pow(PRIMITIVE_ROOT, exp_fifth) != ONE);

    // 2. Basic identities and edge values
    const Field448 two{{2ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL}};
    const Field448 pow2_448{{0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 1ULL}};
    const Field448 q_minus_3 = sub(Q_MINUS_2, ONE);

    const std::vector<Field448> edges = {
        ZERO, ONE, two, PRIMITIVE_ROOT, pow2_448, q_minus_3, Q_MINUS_2, Q_MINUS_1
    };

    LLV_CHECK(add(Q_MINUS_1, ONE) == ZERO);
    LLV_CHECK(sub(ZERO, ONE) == Q_MINUS_1);
    LLV_CHECK(mont_mul(R_MOD_Q, ONE) == ONE);
    LLV_CHECK(from_mont(R_MOD_Q) == ONE);
    LLV_CHECK(to_mont(ONE) == R_MOD_Q);

    for (const auto& a : edges) {
        LLV_CHECK(from_mont(to_mont(a)) == a);
        LLV_CHECK(mont_mul(R_MOD_Q, a) == a);
        LLV_CHECK(mul(a, ONE) == a);
        LLV_CHECK(mul(a, ZERO) == ZERO);
        LLV_CHECK(add(a, ZERO) == a);
        LLV_CHECK(sub(a, ZERO) == a);
        LLV_CHECK(sub(a, a) == ZERO);

        if (!is_zero(a)) {
            const Field448 a_inv = inv(a);
            LLV_CHECK(mul(a, a_inv) == ONE);
        }

        for (const auto& b : edges) {
            const Field448 s = add(a, b);
            LLV_CHECK(s == add(b, a));
            LLV_CHECK(sub(s, b) == a);
            LLV_CHECK(sub(s, a) == b);
            LLV_CHECK(mul(a, b) == mul(b, a));
        }
    }

    // 3. Randomized algebraic checks
    std::mt19937_64 rng(0x123456789ABCDEF0ULL);
    for (int i = 0; i < 2000; ++i) {
        const Field448 a = random_field(rng);
        const Field448 b = random_field(rng);
        const Field448 c = random_field(rng);

        LLV_CHECK(from_mont(to_mont(a)) == a);
        LLV_CHECK(sub(add(a, b), b) == a);
        LLV_CHECK(mul(a, add(b, c)) == add(mul(a, b), mul(a, c)));
        LLV_CHECK(mul(mul(a, b), c) == mul(a, mul(b, c)));

        if (i < 50 && !is_zero(a)) {
            LLV_CHECK(mul(a, inv(a)) == ONE);
        }
    }

    // 4. Primitive 2^k-th roots of unity (including 2^20 and 2^24)
    for (int k = 1; k <= 24; ++k) {
        const uint64_t n = 1ULL << k;
        const Field448 w = root_of_unity(n);
        LLV_CHECK(pow(w, n) == ONE);
        LLV_CHECK(pow(w, n / 2ULL) == Q_MINUS_1);
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
