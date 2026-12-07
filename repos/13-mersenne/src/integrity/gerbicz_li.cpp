#include "integrity/gerbicz_li.hpp"
#include "engine/avx_ntt_backend.hpp"
#include "engine/hash.hpp"

namespace llv::integrity {

GerbiczLiChecker::GerbiczLiChecker(uint64_t check_interval)
    : check_interval_(check_interval) {}

void GerbiczLiChecker::record_verified(
    uint64_t iteration,
    const std::vector<uint64_t>& limbs) {
    has_verified_ = true;
    verified_iter_ = iteration;
    verified_limbs_ = limbs;
    verified_hash_ = engine::hash::sha256_limbs(verified_limbs_);
}

IntegrityCheckResult GerbiczLiChecker::verify_and_recover(
    engine::SquaringEngine& engine,
    uint64_t current_iter,
    size_t num_threads) {
    IntegrityCheckResult res;
    if (!has_verified_) {
        res.ok = false;
        res.rolled_back = false;
        res.message = "Gerbicz-Li check failed: no verified state exists for rollback";
        return res;
    }

    // Check that our own verified snapshot wasn't corrupted in memory
    if (engine::hash::sha256_limbs(verified_limbs_) != verified_hash_) {
        res.ok = false;
        res.rolled_back = false;
        res.message = "Gerbicz-Li check failed: verified snapshot memory corrupted";
        return res;
    }

    if (current_iter < verified_iter_) {
        res.ok = false;
        res.rolled_back = false;
        res.message = "Gerbicz-Li check failed: current iteration precedes verified iteration";
        return res;
    }

    // Replay from verified_iter_ to current_iter on a fresh verifier instance
    engine::AvxNttBackend verifier(engine.params(), num_threads, true);
    verifier.set_limbs(verified_limbs_);
    for (uint64_t it = verified_iter_; it < current_iter; ++it) {
        verifier.step();
    }

    if (verifier.residue_hash256() == engine.residue_hash256()) {
        // Passed! Advance verified state to current_iter
        record_verified(current_iter, engine.get_limbs());
        res.ok = true;
        res.rolled_back = false;
        res.message = "Gerbicz-Li check passed at iteration " + std::to_string(current_iter);
        return res;
    }

    // Mismatch detected: roll back engine to last verified state
    engine.set_limbs(verified_limbs_);
    res.ok = false;
    res.rolled_back = true;
    res.rollback_iteration = verified_iter_;
    res.message = "Gerbicz-Li mismatch at iteration " + std::to_string(current_iter) +
                  "; rolled back to verified iteration " + std::to_string(verified_iter_);
    return res;
}

} // namespace llv::integrity
