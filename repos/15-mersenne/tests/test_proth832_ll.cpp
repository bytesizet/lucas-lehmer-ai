#include "engine/avx_ntt_backend.hpp"
#include "engine/hash.hpp"
#include "engine/proth_ntt_backend.hpp"
#include "engine/scalar_ntt_backend.hpp"
#include "preflight/preflight.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace llv::preflight;
using namespace llv::engine;

namespace {

/// Pack base-2^b limbs (b <= 64) into canonical ceil(p / 64) uint64_t words.
std::vector<uint64_t> pack_to_u64(const NttParams& params, const std::vector<uint64_t>& limbs) {
    const size_t num_u64 = static_cast<size_t>((params.p + 63ULL) / 64ULL);
    std::vector<uint64_t> out(num_u64, 0ULL);
    const uint32_t b = params.limb_bits;
    const size_t L = static_cast<size_t>(params.L);

    size_t bit_pos = 0;
    for (size_t j = 0; j < L; ++j) {
        const uint32_t limb_bits_here =
            (j + 1 < L) ? b : static_cast<uint32_t>(params.p - static_cast<uint64_t>(L - 1) * b);
        for (uint32_t k = 0; k < limb_bits_here; ) {
            const size_t dst_word = (bit_pos + k) / 64;
            const uint32_t dst_off = static_cast<uint32_t>((bit_pos + k) % 64);
            const uint32_t take = std::min<uint32_t>(64U - dst_off, limb_bits_here - k);
            const uint64_t mask = (take == 64U) ? ~0ULL : ((1ULL << take) - 1ULL);
            const uint64_t chunk = (limbs[j] >> k) & mask;
            out[dst_word] |= (chunk << dst_off);
            k += take;
        }
        bit_pos += b;
    }
    return out;
}

} // namespace

int main() {
    // 1. Small primes & composites: step-by-step comparison against Goldilocks and Proth448
    struct Case {
        uint64_t p;
        bool expected_prime;
    };
    const std::vector<Case> small_cases = {
        {3ULL, true},
        {5ULL, true},
        {7ULL, true},
        {11ULL, false},
        {23ULL, false},
        {29ULL, false},
        {127ULL, true},
    };

    for (const auto& c : small_cases) {
        const auto pf_gold = validate_and_size(c.p, FieldType::Goldilocks);
        const auto pf_448 = validate_and_size(c.p, FieldType::Proth448);
        const auto pf_832 = validate_and_size(c.p, FieldType::Proth832);
        LLV_CHECK(pf_gold.ok);
        LLV_CHECK(pf_448.ok);
        LLV_CHECK(pf_832.ok);

        ScalarNttBackend gold(pf_gold.params);
        Proth448NttBackend p448(pf_448.params, 1);
        Proth832NttBackend p832_1(pf_832.params, 1);
        Proth832NttBackend p832_4(pf_832.params, 4);

        for (uint64_t iter = 0; iter < c.p - 2; ++iter) {
            gold.step();
            p448.step();
            p832_1.step();
            p832_4.step();

            const auto gold_u64 = pack_to_u64(pf_gold.params, gold.get_limbs());
            LLV_CHECK(p832_1.get_limbs() == gold_u64);
            LLV_CHECK(p832_1.get_limbs() == p448.get_limbs());
            LLV_CHECK_EQ(p832_1.residue_hash64(), hash::fnv1a_64(gold_u64));
            LLV_CHECK_EQ(p832_1.residue_hash64(), p448.residue_hash64());
            LLV_CHECK(p832_1.residue_hash256() == hash::sha256_limbs(gold_u64));
            LLV_CHECK(p832_1.residue_hash256() == p448.residue_hash256());

            LLV_CHECK_EQ(p832_4.residue_hash64(), p832_1.residue_hash64());
            LLV_CHECK(p832_4.residue_hash256() == p832_1.residue_hash256());
        }

        LLV_CHECK_EQ(gold.is_zero(), c.expected_prime);
        LLV_CHECK_EQ(p448.is_zero(), c.expected_prime);
        LLV_CHECK_EQ(p832_1.is_zero(), c.expected_prime);
        LLV_CHECK_EQ(p832_4.is_zero(), c.expected_prime);
    }

    // 2. Larger Mersenne primes: p = 11213 and p = 19937 against AvxNttBackend and Proth448
    for (uint64_t p : {11213ULL, 19937ULL}) {
        const auto pf_gold = validate_and_size(p, FieldType::Goldilocks);
        const auto pf_448 = validate_and_size(p, FieldType::Proth448);
        const auto pf_832 = validate_and_size(p, FieldType::Proth832);
        LLV_CHECK(pf_gold.ok);
        LLV_CHECK(pf_448.ok);
        LLV_CHECK(pf_832.ok);

        AvxNttBackend avx(pf_gold.params, 4, true);
        Proth448NttBackend p448(pf_448.params, 4);
        Proth832NttBackend p832(pf_832.params, 4);

        for (uint64_t iter = 0; iter < p - 2; ++iter) {
            avx.step();
            p448.step();
            p832.step();
        }

        LLV_CHECK(avx.is_zero());
        LLV_CHECK(p448.is_zero());
        LLV_CHECK(p832.is_zero());

        const auto avx_u64 = pack_to_u64(pf_gold.params, avx.get_limbs());
        LLV_CHECK(p832.get_limbs() == avx_u64);
        LLV_CHECK(p832.get_limbs() == p448.get_limbs());
        LLV_CHECK_EQ(p832.residue_hash64(), hash::fnv1a_64(avx_u64));
        LLV_CHECK_EQ(p832.residue_hash64(), p448.residue_hash64());
        LLV_CHECK(p832.residue_hash256() == hash::sha256_limbs(avx_u64));
        LLV_CHECK(p832.residue_hash256() == p448.residue_hash256());

        // set_limbs / get_limbs round-trip
        Proth832NttBackend p832_copy(pf_832.params, 1);
        p832_copy.set_limbs(avx_u64);
        LLV_CHECK(p832_copy.get_limbs() == avx_u64);
        LLV_CHECK(p832_copy.is_zero());
    }

    // 3. Multi-threaded consistency (1 vs 4 threads) on p = 11213
    {
        const auto pf_832 = validate_and_size(11213ULL, FieldType::Proth832);
        LLV_CHECK(pf_832.ok);
        Proth832NttBackend p1(pf_832.params, 1);
        Proth832NttBackend p4(pf_832.params, 4);
        for (uint64_t iter = 0; iter < 50; ++iter) {
            p1.step();
            p4.step();
        }
        LLV_CHECK_EQ(p1.residue_hash64(), p4.residue_hash64());
        LLV_CHECK(p1.residue_hash256() == p4.residue_hash256());
    }

    // 4. 1D vs 2D residue equivalence and multi-thread (1 vs 8 threads) consistency
    for (uint64_t p : {127ULL, 11213ULL, 19937ULL}) {
        const auto pf_2d = validate_and_size(p, FieldType::Proth832, MatrixMode::TwoD);
        const auto pf_1d = validate_and_size(p, FieldType::Proth832, MatrixMode::OneD);
        LLV_CHECK(pf_2d.ok && pf_1d.ok);
        LLV_CHECK_EQ(pf_1d.params.R, 1ULL);
        LLV_CHECK_EQ(pf_1d.params.C, pf_1d.params.N);

        Proth832NttBackend p2d(pf_2d.params, 4);
        Proth832NttBackend p1d_1(pf_1d.params, 1);
        Proth832NttBackend p1d_8(pf_1d.params, 8);

        for (uint64_t iter = 0; iter < p - 2; ++iter) {
            p2d.step();
            p1d_1.step();
            p1d_8.step();
        }

        LLV_CHECK_EQ(p1d_1.is_zero(), p2d.is_zero());
        LLV_CHECK_EQ(p1d_8.is_zero(), p2d.is_zero());
        LLV_CHECK(p1d_1.is_zero());
        LLV_CHECK_EQ(p1d_1.residue_hash64(), p2d.residue_hash64());
        LLV_CHECK_EQ(p1d_8.residue_hash64(), p2d.residue_hash64());
        LLV_CHECK(p1d_1.residue_hash256() == p2d.residue_hash256());
        LLV_CHECK(p1d_8.residue_hash256() == p2d.residue_hash256());
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
