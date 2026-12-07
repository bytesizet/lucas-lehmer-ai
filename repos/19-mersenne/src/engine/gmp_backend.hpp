#pragma once

#include "engine/squaring_engine.hpp"
#include "engine/thread_pool.hpp"

#include <gmp.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace llv::engine {

class GmpBackend final : public SquaringEngine {
public:
    static constexpr size_t kDefaultKaratsubaThreshold = 128;

    explicit GmpBackend(const preflight::NttParams& params,
                        size_t karatsuba_levels = 0,
                        size_t karatsuba_threshold = kDefaultKaratsubaThreshold);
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

    struct KaratsubaNode {
        const mp_limb_t* in_ptr = nullptr;
        mp_limb_t* out_ptr = nullptr;
        mp_size_t in_len = 0;
        mp_size_t m = 0;
        mp_size_t h = 0;
        std::vector<mp_limb_t> sum_buf;
        std::vector<mp_limb_t> p1;
    };

    struct KaratsubaLeaf {
        const mp_limb_t* in_ptr = nullptr;
        mp_limb_t* out_ptr = nullptr;
        mp_size_t in_len = 0;
    };

    size_t karatsuba_levels_ = 0;
    size_t karatsuba_threshold_ = kDefaultKaratsubaThreshold;
    size_t effective_depth_ = 0;
    std::unique_ptr<ThreadPool> pool_;
    std::vector<KaratsubaNode> nodes_;
    std::vector<KaratsubaLeaf> leaves_;
};

} // namespace llv::engine
