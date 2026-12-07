#pragma once

#include "engine/squaring_engine.hpp"

#include <cstdint>
#include <vector>

namespace llv::engine {

class ScalarNttBackend final : public SquaringEngine {
public:
    explicit ScalarNttBackend(const preflight::NttParams& params);

    const preflight::NttParams& params() const override { return params_; }

    void set_initial_four() override;
    void set_limbs(const std::vector<uint64_t>& limbs) override;
    std::vector<uint64_t> get_limbs() const override;

    void step() override;
    bool is_zero() const override;
    uint64_t residue_hash64() const override;
    std::array<uint8_t, 32> residue_hash256() const override;

    /// Helper: carry-propagate, fold mod (2^p - 1), and subtract 2.
    static void carry_fold_sub2(
        const preflight::NttParams& params,
        std::vector<uint64_t>& conv_buf,
        std::vector<uint64_t>& out_limbs);

private:
    void ntt_forward(std::vector<uint64_t>& a) const;
    void ntt_inverse(std::vector<uint64_t>& a) const;

    preflight::NttParams params_;
    std::vector<uint64_t> limbs_;
    std::vector<uint64_t> buf_;
    std::vector<uint64_t> roots_fwd_;
    std::vector<uint64_t> roots_inv_;
    uint64_t n_inv_ = 0;
};

} // namespace llv::engine
