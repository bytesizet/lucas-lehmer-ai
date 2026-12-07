#pragma once

#include "engine/squaring_engine.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace llv::integrity {

struct IntegrityCheckResult {
    bool ok = true;
    bool rolled_back = false;
    uint64_t rollback_iteration = 0;
    std::string message;
};

/// Periodic Gerbicz-Li style verification & rollback manager.
/// Maintains a verified baseline (iteration + canonical limbs + SHA-256 digest)
/// and verifies engine progress against it on check intervals.
class GerbiczLiChecker {
public:
    explicit GerbiczLiChecker(uint64_t check_interval = 20000);

    uint64_t check_interval() const noexcept { return check_interval_; }
    bool has_verified_state() const noexcept { return has_verified_; }
    uint64_t verified_iteration() const noexcept { return verified_iter_; }

    /// Record a known-good verified state (e.g. initial s_0 = 4 or after a passing check).
    void record_verified(uint64_t iteration, const std::vector<uint64_t>& limbs);

    /// Verify engine state at `current_iter` by replaying from `verified_iter_`
    /// on an independent verifier instance and comparing 256-bit residue hashes.
    /// On mismatch, rolls `engine` back to `verified_limbs_` if available.
    IntegrityCheckResult verify_and_recover(
        engine::SquaringEngine& engine,
        uint64_t current_iter,
        size_t num_threads = 1);

private:
    uint64_t check_interval_;
    bool has_verified_ = false;
    uint64_t verified_iter_ = 0;
    std::vector<uint64_t> verified_limbs_;
    std::array<uint8_t, 32> verified_hash_{};
};

} // namespace llv::integrity
