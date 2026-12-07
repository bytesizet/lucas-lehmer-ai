#include "engine/avx_ntt_backend.hpp"
#include "engine/scalar_ntt_backend.hpp"
#include "preflight/preflight.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <vector>

using namespace llv::preflight;
using namespace llv::engine;

int main() {
    // Compare ScalarNttBackend vs AvxNttBackend (1 thread, 8 threads, and scalar fallback)
    for (uint64_t p : {3ULL, 5ULL, 7ULL, 11ULL, 13ULL, 23ULL, 127ULL, 1279ULL}) {
        auto pf = validate_and_size(p);
        LLV_CHECK(pf.ok);

        ScalarNttBackend scalar(pf.params);
        AvxNttBackend avx_1(pf.params, 1, true);
        AvxNttBackend avx_8(pf.params, 8, true);
        AvxNttBackend fallback(pf.params, 4, false);

        for (uint64_t iter = 0; iter < p - 2; ++iter) {
            scalar.step();
            avx_1.step();
            avx_8.step();
            fallback.step();

            if (iter < 10 || iter == p - 3) {
                LLV_CHECK_EQ(avx_1.residue_hash64(), scalar.residue_hash64());
                LLV_CHECK_EQ(avx_8.residue_hash64(), scalar.residue_hash64());
                LLV_CHECK_EQ(fallback.residue_hash64(), scalar.residue_hash64());
            }
        }

        LLV_CHECK_EQ(avx_1.is_zero(), scalar.is_zero());
        LLV_CHECK_EQ(avx_8.is_zero(), scalar.is_zero());
        LLV_CHECK_EQ(fallback.is_zero(), scalar.is_zero());
        LLV_CHECK(avx_1.residue_hash256() == scalar.residue_hash256());
        LLV_CHECK(avx_8.residue_hash256() == scalar.residue_hash256());
        LLV_CHECK(fallback.residue_hash256() == scalar.residue_hash256());
    }

    // Also test p = 19937 with 8-thread AVX2 backend (fast!)
    {
        auto pf = validate_and_size(19937ULL);
        LLV_CHECK(pf.ok);
        AvxNttBackend avx_8(pf.params, 8, true);
        for (uint64_t iter = 0; iter < 19937ULL - 2; ++iter) {
            avx_8.step();
        }
        LLV_CHECK(avx_8.is_zero());
    }

    // Compare 1D mode (1 and 8 threads) vs 2D mode
    for (uint64_t p : {127ULL, 11213ULL, 19937ULL}) {
        auto pf_2d = validate_and_size(p, FieldType::Goldilocks, MatrixMode::TwoD);
        auto pf_1d = validate_and_size(p, FieldType::Goldilocks, MatrixMode::OneD);
        LLV_CHECK(pf_2d.ok && pf_1d.ok);
        LLV_CHECK_EQ(pf_1d.params.R, 1ULL);
        LLV_CHECK_EQ(pf_1d.params.C, pf_1d.params.N);

        AvxNttBackend b2d(pf_2d.params, 4, true);
        AvxNttBackend b1d_1(pf_1d.params, 1, true);
        AvxNttBackend b1d_8(pf_1d.params, 8, true);

        for (uint64_t iter = 0; iter < p - 2; ++iter) {
            b2d.step();
            b1d_1.step();
            b1d_8.step();
        }

        LLV_CHECK_EQ(b1d_1.is_zero(), b2d.is_zero());
        LLV_CHECK_EQ(b1d_8.is_zero(), b2d.is_zero());
        LLV_CHECK(b1d_1.is_zero());
        LLV_CHECK_EQ(b1d_1.residue_hash64(), b2d.residue_hash64());
        LLV_CHECK_EQ(b1d_8.residue_hash64(), b2d.residue_hash64());
        LLV_CHECK(b1d_1.residue_hash256() == b2d.residue_hash256());
        LLV_CHECK(b1d_8.residue_hash256() == b2d.residue_hash256());
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
