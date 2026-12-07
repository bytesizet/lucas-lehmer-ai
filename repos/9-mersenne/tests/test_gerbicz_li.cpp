#include "engine/avx_ntt_backend.hpp"
#include "integrity/gerbicz_li.hpp"
#include "preflight/preflight.hpp"
#include "test_harness.hpp"

#include <cstdint>
#include <vector>

using namespace llv::preflight;
using namespace llv::engine;
using namespace llv::integrity;

int main() {
    // Run Lucas-Lehmer on M_127 (125 iterations), inject a bit-flip at iteration 80,
    // verify detection and rollback to iteration 50, then finish to 125 and confirm prime!
    const uint64_t p = 127ULL;
    auto pf = validate_and_size(p);
    LLV_CHECK(pf.ok);

    AvxNttBackend engine(pf.params, 2, true);
    GerbiczLiChecker checker(50);
    checker.record_verified(0, engine.get_limbs());

    uint64_t iter = 0;
    const uint64_t target = p - 2;
    bool injected = false;
    bool caught = false;

    while (iter < target) {
        engine.step();
        ++iter;

        if (iter == 50) {
            auto res = checker.verify_and_recover(engine, iter, 2);
            LLV_CHECK(res.ok);
            LLV_CHECK(!res.rolled_back);
        }

        if (iter == 80 && !injected) {
            injected = true;
            // Inject a silent bit-flip in limb 0
            auto bad_limbs = engine.get_limbs();
            bad_limbs[0] ^= 1ULL;
            engine.set_limbs(bad_limbs);

            auto res = checker.verify_and_recover(engine, iter, 2);
            LLV_CHECK(!res.ok);
            LLV_CHECK(res.rolled_back);
            LLV_CHECK_EQ(res.rollback_iteration, 50ULL);
            iter = res.rollback_iteration;
            caught = true;
        }
    }

    LLV_CHECK(caught);
    LLV_CHECK(engine.is_zero());

    // Also verify failure when no verified state exists
    {
        GerbiczLiChecker empty_checker(10);
        auto res = empty_checker.verify_and_recover(engine, 10, 1);
        LLV_CHECK(!res.ok);
        LLV_CHECK(!res.rolled_back);
    }

    return ::llv::test::failure_count() == 0 ? 0 : 1;
}
