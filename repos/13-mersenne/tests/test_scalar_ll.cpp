#include "engine/scalar_ntt_backend.hpp"
#include "preflight/preflight.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <vector>

using namespace llv::preflight;
using namespace llv::engine;

namespace {

bool run_ll(uint64_t p) {
    auto pf = validate_and_size(p);
    LLV_CHECK(pf.ok);
    ScalarNttBackend engine(pf.params);
    engine.set_initial_four();
    for (uint64_t iter = 0; iter < p - 2; ++iter) {
        engine.step();
    }
    return engine.is_zero();
}

} // namespace

int main() {
    // Known Mersenne primes: p = 3, 5, 7, 13, 127, 11213, 19937
    const std::vector<uint64_t> mersenne_primes = {
        3ULL, 5ULL, 7ULL, 13ULL, 127ULL, 11213ULL, 19937ULL
    };
    for (uint64_t p : mersenne_primes) {
        LLV_CHECK_MSG(run_ll(p), "Expected M_" + std::to_string(p) + " to be PRIME");
    }

    // Known Mersenne composites: p = 11, 23, 29
    const std::vector<uint64_t> mersenne_composites = {
        11ULL, 23ULL, 29ULL
    };
    for (uint64_t p : mersenne_composites) {
        LLV_CHECK_MSG(!run_ll(p), "Expected M_" + std::to_string(p) + " to be COMPOSITE");
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
