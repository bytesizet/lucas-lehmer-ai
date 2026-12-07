#pragma once

#include "engine/squaring_engine.hpp"

#include <gmp.h>

#include <array>
#include <cstdint>
#include <vector>

namespace llv::engine {

class GmpBackend final : public SquaringEngine {
public:
    explicit GmpBackend(const preflight::NttParams& params);
    ~GmpBackend() override = default;

    GmpBackend(const GmpBackend&) = delete;
    GmpBackend& operator=(const GmpBackend&) = delete;

    const preflight::NttParams& params() const override { return params_; }

    void set_initial_four() override;
    void set_limbs(const std::vector<uint64_t>& limbs) override;
    std::vector<uint64_t> get_limbs() const override;

    void step() override;
    bool is_zero() const override;
    uint64_t residue_hash64() const override;
    std::array<uint8_t, 32> residue_hash256() const override;

private:
    preflight::NttParams params_;
    size_t limb_words_ = 0;
    uint32_t top_bits_ = 0;
    mp_limb_t top_mask_ = 0;

    std::vector<mp_limb_t> s_;
    std::vector<mp_limb_t> prod_;
    std::vector<mp_limb_t> hi_;
};

} // namespace llv::engine
