#include "preflight/preflight.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <vector>

using namespace llv::preflight;

int main() {
    // 1. Small primes and composites
    LLV_CHECK(!is_prime_u64(0));
    LLV_CHECK(!is_prime_u64(1));
    LLV_CHECK(is_prime_u64(2));
    LLV_CHECK(is_prime_u64(3));
    LLV_CHECK(!is_prime_u64(4));
    LLV_CHECK(is_prime_u64(5));
    LLV_CHECK(is_prime_u64(7));
    LLV_CHECK(!is_prime_u64(9));
    LLV_CHECK(is_prime_u64(11));
    LLV_CHECK(is_prime_u64(127));
    LLV_CHECK(is_prime_u64(19937));
    LLV_CHECK(is_prime_u64(100000007ULL));
    LLV_CHECK(!is_prime_u64(100000000ULL));

    // 2. Carmichael numbers (must all be rejected)
    const std::vector<uint64_t> carmichael = {
        561ULL, 1105ULL, 1729ULL, 2465ULL, 2821ULL, 6601ULL, 8911ULL,
        41041ULL, 340561ULL, 825265ULL, 321197185ULL
    };
    for (uint64_t c : carmichael) {
        LLV_CHECK_MSG(!is_prime_u64(c), "Carmichael number " + std::to_string(c));
    }

    // 3. Large 64-bit primes & composites
    LLV_CHECK(is_prime_u64(4294967291ULL));
    LLV_CHECK(is_prime_u64(18446744073709551557ULL)); // largest 64-bit prime
    LLV_CHECK(!is_prime_u64(18446744073709551615ULL));
    LLV_CHECK(!is_prime_u64(341550071728321ULL)); // strong pseudoprime to bases <= 17

    // 4. Preflight validation (p > 2)
    LLV_CHECK(!validate_and_size(0).ok);
    LLV_CHECK(!validate_and_size(1).ok);
    LLV_CHECK(!validate_and_size(2).ok);
    LLV_CHECK(!validate_and_size(100000000ULL).ok);

    // 5. Parameter sizing for small exponents
    for (uint64_t p : {3ULL, 5ULL, 7ULL, 13ULL, 127ULL, 11213ULL, 19937ULL}) {
        auto r = validate_and_size(p);
        LLV_CHECK(r.ok);
        LLV_CHECK_EQ(r.params.p, p);
        LLV_CHECK(r.params.N >= 2 * r.params.L);
        LLV_CHECK_EQ(r.params.R * r.params.C, r.params.N);
        const unsigned __int128 max_limb = (1ULL << r.params.limb_bits) - 1ULL;
        const unsigned __int128 max_conv =
            static_cast<unsigned __int128>(r.params.L) * max_limb * max_limb;
        LLV_CHECK(max_conv < GOLDILOCKS_Q);
    }

    // 6. Parameter sizing for p = 100,000,007 (Goldilocks)
    {
        auto r = validate_and_size(100000007ULL);
        LLV_CHECK(r.ok);
        LLV_CHECK(r.params.field == FieldType::Goldilocks);
        LLV_CHECK_EQ(r.params.limb_bits, 18U);
        LLV_CHECK_EQ(r.params.L, 5555556ULL);
        LLV_CHECK_EQ(r.params.N, 1ULL << 24);
        LLV_CHECK_EQ(r.params.R, 4096ULL);
        LLV_CHECK_EQ(r.params.C, 4096ULL);
    }

    // 7. Parameter sizing for p = 100,000,007 (Proth448)
    {
        auto r = validate_and_size(100000007ULL, FieldType::Proth448);
        LLV_CHECK(r.ok);
        LLV_CHECK(r.params.field == FieldType::Proth448);
        LLV_CHECK_EQ(r.params.limb_bits, 216U);
        LLV_CHECK_EQ(r.params.L, 462963ULL);
        LLV_CHECK_EQ(r.params.N, 1ULL << 20);
        LLV_CHECK_EQ(r.params.R, 1024ULL);
        LLV_CHECK_EQ(r.params.C, 1024ULL);
    }

    // 8. Parameter sizing for p = 100,000,007 (Proth832)
    {
        auto r = validate_and_size(100000007ULL, FieldType::Proth832);
        LLV_CHECK(r.ok);
        LLV_CHECK(r.params.field == FieldType::Proth832);
        LLV_CHECK_EQ(r.params.limb_bits, 410U);
        LLV_CHECK_EQ(r.params.L, 243903ULL);
        LLV_CHECK_EQ(r.params.N, 1ULL << 19);
        LLV_CHECK_EQ(r.params.R, 512ULL);
        LLV_CHECK_EQ(r.params.C, 1024ULL);
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
