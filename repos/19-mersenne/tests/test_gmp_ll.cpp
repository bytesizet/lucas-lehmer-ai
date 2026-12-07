#include "engine/gmp_backend.hpp"
#include "engine/scalar_ntt_backend.hpp"
#include "preflight/preflight.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <vector>

using namespace llv::preflight;
using namespace llv::engine;

namespace {

bool run_ll_gmp(uint64_t p) {
    auto pf = validate_and_size(p);
    LLV_CHECK(pf.ok);
    GmpBackend engine(pf.params);
    engine.set_initial_four();
    for (uint64_t iter = 0; iter < p - 2; ++iter) {
        engine.step();
    }
    return engine.is_zero();
}

void verify_equivalence(uint64_t p) {
    auto pf = validate_and_size(p);
    LLV_CHECK(pf.ok);

    GmpBackend gmp_eng(pf.params);
    ScalarNttBackend ntt_eng(pf.params);
    gmp_eng.set_initial_four();
    ntt_eng.set_initial_four();

    for (uint64_t iter = 0; iter < p - 2; ++iter) {
        gmp_eng.step();
        ntt_eng.step();

        if (p <= 127) {
            LLV_CHECK_EQ(gmp_eng.residue_hash64(), ntt_eng.residue_hash64());
            LLV_CHECK(gmp_eng.residue_hash256() == ntt_eng.residue_hash256());
        }
    }

    LLV_CHECK_EQ(gmp_eng.is_zero(), ntt_eng.is_zero());
    LLV_CHECK_EQ(gmp_eng.residue_hash64(), ntt_eng.residue_hash64());
    LLV_CHECK(gmp_eng.residue_hash256() == ntt_eng.residue_hash256());
}

void verify_limb_roundtrip(uint64_t p) {
    auto pf = validate_and_size(p);
    LLV_CHECK(pf.ok);

    GmpBackend a(pf.params);
    a.set_initial_four();
    const uint64_t split = (p - 2) / 2;
    for (uint64_t iter = 0; iter < split; ++iter) {
        a.step();
    }

    const auto saved_limbs = a.get_limbs();
    LLV_CHECK_EQ(saved_limbs.size(), static_cast<size_t>(pf.params.L));

    GmpBackend b(pf.params);
    b.set_limbs(saved_limbs);
    LLV_CHECK(b.get_limbs() == saved_limbs);
    LLV_CHECK_EQ(b.residue_hash64(), a.residue_hash64());
    LLV_CHECK(b.residue_hash256() == a.residue_hash256());

    for (uint64_t iter = split; iter < p - 2; ++iter) {
        a.step();
        b.step();
    }

    LLV_CHECK_EQ(b.is_zero(), a.is_zero());
    LLV_CHECK_EQ(b.residue_hash64(), a.residue_hash64());
    LLV_CHECK(b.residue_hash256() == a.residue_hash256());
}

void verify_karatsuba_equivalence(uint64_t p, size_t levels, size_t threshold) {
    auto pf = validate_and_size(p);
    LLV_CHECK(pf.ok);

    GmpBackend base(pf.params, 0);
    GmpBackend kara(pf.params, levels, threshold);
    base.set_initial_four();
    kara.set_initial_four();

    for (uint64_t iter = 0; iter < p - 2; ++iter) {
        base.step();
        kara.step();

        if (p <= 127) {
            LLV_CHECK(base.get_limbs() == kara.get_limbs());
            LLV_CHECK_EQ(base.residue_hash64(), kara.residue_hash64());
            LLV_CHECK(base.residue_hash256() == kara.residue_hash256());
        }
    }

    LLV_CHECK_EQ(base.is_zero(), kara.is_zero());
    LLV_CHECK(base.get_limbs() == kara.get_limbs());
    LLV_CHECK_EQ(base.residue_hash64(), kara.residue_hash64());
    LLV_CHECK(base.residue_hash256() == kara.residue_hash256());
}

} // namespace

int main() {
    // Known Mersenne primes: p = 3, 5, 7, 127, 11213, 19937
    const std::vector<uint64_t> mersenne_primes = {
        3ULL, 5ULL, 7ULL, 127ULL, 11213ULL, 19937ULL
    };
    for (uint64_t p : mersenne_primes) {
        LLV_CHECK_MSG(run_ll_gmp(p), "Expected M_" + std::to_string(p) + " to be PRIME");
    }

    // Known Mersenne composites: p = 11, 23, 29
    const std::vector<uint64_t> mersenne_composites = {
        11ULL, 23ULL, 29ULL
    };
    for (uint64_t p : mersenne_composites) {
        LLV_CHECK_MSG(!run_ll_gmp(p), "Expected M_" + std::to_string(p) + " to be COMPOSITE");
    }

    // Exact canonical residue hash equivalence against ScalarNttBackend
    for (uint64_t p : {3ULL, 5ULL, 7ULL, 11ULL, 23ULL, 127ULL, 11213ULL, 19937ULL}) {
        verify_equivalence(p);
    }

    // Limb round-trip (checkpoint / Gerbicz-Li compatibility)
    verify_limb_roundtrip(127ULL);
    verify_limb_roundtrip(23ULL);

    // Multi-level Karatsuba equivalence (levels 1..3 + clamping at 4, fallback on small p and forced low threshold)
    for (size_t levels : {size_t(1), size_t(2), size_t(3), size_t(4)}) {
        for (uint64_t p : {3ULL, 5ULL, 7ULL, 127ULL, 11213ULL, 19937ULL}) {
            verify_karatsuba_equivalence(p, levels, GmpBackend::kDefaultKaratsubaThreshold);
            verify_karatsuba_equivalence(p, levels, 2ULL);
        }
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
