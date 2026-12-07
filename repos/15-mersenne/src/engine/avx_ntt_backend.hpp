#pragma once

#include "engine/squaring_engine.hpp"
#include "engine/thread_pool.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace llv::engine {

class AvxNttBackend final : public SquaringEngine {
public:
    AvxNttBackend(
        const preflight::NttParams& params,
        size_t num_threads = 1,
        bool allow_avx2 = true);

    const preflight::NttParams& params() const override { return params_; }

    void set_initial_four() override;
    void set_limbs(const std::vector<uint64_t>& limbs) override;
    std::vector<uint64_t> get_limbs() const override;

    void step() override;
    bool is_zero() const override;
    uint64_t residue_hash64() const override;
    std::array<uint8_t, 32> residue_hash256() const override;

    bool using_avx2() const noexcept { return use_avx2_; }
    size_t num_threads() const noexcept { return pool_.num_threads(); }

private:
    struct SubNttPlan {
        size_t len = 0;
        std::vector<size_t> bitrev;
        std::vector<uint64_t> roots_fwd;
        std::vector<uint64_t> roots_inv;
    };

    static SubNttPlan build_plan(size_t len);

    void run_1d_ntt(uint64_t* data, const SubNttPlan& plan, bool inverse, uint64_t scale) const;
    void run_1d_ntt_parallel(uint64_t* data, const SubNttPlan& plan, bool inverse, uint64_t scale);
    void step_1d();

    preflight::NttParams params_;
    ThreadPool pool_;
    bool use_avx2_ = false;

    std::vector<uint64_t> buf_;
    std::vector<uint64_t> tmp_;

    SubNttPlan plan_r_;
    SubNttPlan plan_c_;
    std::vector<uint64_t> row_step_fwd_;
    std::vector<uint64_t> row_step_inv_;
    uint64_t n_inv_ = 0;
};

} // namespace llv::engine
