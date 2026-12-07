#include "engine/proth_field.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <random>
#include <vector>

using F = llv::engine::Proth832;
using Elem = F::Element;

namespace {

Elem random_field(std::mt19937_64& rng) {
    Elem f{};
    for (size_t i = 0; i + 1 < F::WORDS; ++i) {
        f.w[i] = rng();
    }
    f.w[F::WORDS - 1] = rng() % F::TOP_K; // < 123 * 2^832 < q
    return f;
}

} // namespace

int main() {
    // 1. Proth's theorem primality check for q = 123 * 2^832 + 1
    // (q - 1) / 2 = 123 * 2^831: word 12 (bits 768..831), bit 63; word 13 has 123 >> 1 = 61
    Elem exp_half = F::ZERO;
    exp_half.w[12] = F::K_VAL << 63;
    exp_half.w[13] = F::K_VAL >> 1;
    LLV_CHECK(F::pow(F::PRIMITIVE_ROOT, exp_half) == F::Q_MINUS_1);

    // Verify 13 is a primitive root mod q (123 = 3 * 41):
    // (q - 1) / 3 = 41 * 2^832, (q - 1) / 41 = 3 * 2^832
    Elem exp_third = F::ZERO;
    exp_third.w[13] = 41ULL;
    LLV_CHECK(F::pow(F::PRIMITIVE_ROOT, exp_third) != F::ONE);

    Elem exp_41st = F::ZERO;
    exp_41st.w[13] = 3ULL;
    LLV_CHECK(F::pow(F::PRIMITIVE_ROOT, exp_41st) != F::ONE);

    // 2. Basic identities and edge values
    Elem two{};
    two.w[0] = 2ULL;
    Elem pow2_832{};
    pow2_832.w[13] = 1ULL;
    const Elem q_minus_3 = F::sub(F::Q_MINUS_2, F::ONE);

    const std::vector<Elem> edges = {
        F::ZERO, F::ONE, two, F::PRIMITIVE_ROOT, pow2_832, q_minus_3, F::Q_MINUS_2, F::Q_MINUS_1
    };

    LLV_CHECK(F::add(F::Q_MINUS_1, F::ONE) == F::ZERO);
    LLV_CHECK(F::sub(F::ZERO, F::ONE) == F::Q_MINUS_1);
    LLV_CHECK(F::mont_mul(F::R_MOD_Q, F::ONE) == F::ONE);
    LLV_CHECK(F::from_mont(F::R_MOD_Q) == F::ONE);
    LLV_CHECK(F::to_mont(F::ONE) == F::R_MOD_Q);

    for (const auto& a : edges) {
        LLV_CHECK(F::from_mont(F::to_mont(a)) == a);
        LLV_CHECK(F::mont_mul(F::R_MOD_Q, a) == a);
        LLV_CHECK(F::mul(a, F::ONE) == a);
        LLV_CHECK(F::mul(a, F::ZERO) == F::ZERO);
        LLV_CHECK(F::add(a, F::ZERO) == a);
        LLV_CHECK(F::sub(a, F::ZERO) == a);
        LLV_CHECK(F::sub(a, a) == F::ZERO);

        if (!F::is_zero(a)) {
            const Elem a_inv = F::inv(a);
            LLV_CHECK(F::mul(a, a_inv) == F::ONE);
        }

        for (const auto& b : edges) {
            const Elem s = F::add(a, b);
            LLV_CHECK(s == F::add(b, a));
            LLV_CHECK(F::sub(s, b) == a);
            LLV_CHECK(F::sub(s, a) == b);
            LLV_CHECK(F::mul(a, b) == F::mul(b, a));
        }
    }

    // 3. Randomized algebraic checks
    std::mt19937_64 rng(0xCAFEBABE12345678ULL);
    for (int i = 0; i < 1000; ++i) {
        const Elem a = random_field(rng);
        const Elem b = random_field(rng);
        const Elem c = random_field(rng);

        LLV_CHECK(F::from_mont(F::to_mont(a)) == a);
        LLV_CHECK(F::sub(F::add(a, b), b) == a);
        LLV_CHECK(F::mul(a, F::add(b, c)) == F::add(F::mul(a, b), F::mul(a, c)));
        LLV_CHECK(F::mul(F::mul(a, b), c) == F::mul(a, F::mul(b, c)));

        if (i < 30 && !F::is_zero(a)) {
            LLV_CHECK(F::mul(a, F::inv(a)) == F::ONE);
        }
    }

    // 4. Primitive 2^k-th roots of unity (including 2^19 and 2^20)
    for (int k = 1; k <= 24; ++k) {
        const uint64_t n = 1ULL << k;
        const Elem w = F::root_of_unity(n);
        LLV_CHECK(F::pow(w, n) == F::ONE);
        LLV_CHECK(F::pow(w, n / 2ULL) == F::Q_MINUS_1);
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
