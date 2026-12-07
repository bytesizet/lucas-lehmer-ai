#include "engine/goldilocks.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <random>
#include <vector>

using namespace llv::engine::goldilocks;

namespace {

uint64_t ref_add(uint64_t a, uint64_t b) {
    return static_cast<uint64_t>((static_cast<uint128_t>(a) + b) % Q);
}

uint64_t ref_sub(uint64_t a, uint64_t b) {
    return (a >= b) ? (a - b) : static_cast<uint64_t>(Q - b + a);
}

uint64_t ref_mul(uint64_t a, uint64_t b) {
    return static_cast<uint64_t>((static_cast<uint128_t>(a) * b) % Q);
}

uint64_t ref_pow(uint64_t base, uint64_t exp) {
    uint64_t r = 1;
    base %= Q;
    while (exp > 0) {
        if (exp & 1ULL) r = ref_mul(r, base);
        base = ref_mul(base, base);
        exp >>= 1;
    }
    return r;
}

} // namespace

int main() {
    // Edge values
    const std::vector<uint64_t> edges = {
        0ULL, 1ULL, 2ULL, 7ULL, EPSILON, EPSILON + 1ULL,
        1ULL << 32, (1ULL << 63), Q - 2ULL, Q - 1ULL
    };

    for (uint64_t a : edges) {
        for (uint64_t b : edges) {
            LLV_CHECK_EQ(add(a, b), ref_add(a, b));
            LLV_CHECK_EQ(sub(a, b), ref_sub(a, b));
            LLV_CHECK_EQ(mul(a, b), ref_mul(a, b));
        }
        if (a != 0) {
            uint64_t a_inv = inv(a);
            LLV_CHECK_EQ(mul(a, a_inv), 1ULL);
            LLV_CHECK_EQ(a_inv, ref_pow(a, Q - 2ULL));
        }
    }

    // Randomized tests against __uint128_t reference
    std::mt19937_64 rng(0xDEADBEEFCAFEBABEULL);
    for (int i = 0; i < 50000; ++i) {
        uint64_t a = rng() % Q;
        uint64_t b = rng() % Q;
        LLV_CHECK_EQ(add(a, b), ref_add(a, b));
        LLV_CHECK_EQ(sub(a, b), ref_sub(a, b));
        LLV_CHECK_EQ(mul(a, b), ref_mul(a, b));
    }

    // Primitive roots of unity
    for (int k = 1; k <= 24; ++k) {
        uint64_t n = 1ULL << k;
        uint64_t w = root_of_unity(n);
        LLV_CHECK_EQ(pow(w, n), 1ULL);
        LLV_CHECK_EQ(pow(w, n / 2), Q - 1ULL);
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
