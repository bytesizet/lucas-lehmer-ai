#pragma once

#include "engine/proth448.hpp"
#include "engine/squaring_engine.hpp"
#include "engine/thread_pool.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace llv::engine {

class Proth448NttBackend final : public SquaringEngine {
public:
    Proth448NttBackend(
        const preflight::NttParams& params,
        size_t num_threads = 1);

    const preflight::NttParams& params() const override { return params_; }

    void set_initial_four() override;
    void set_limbs(const std::vector<uint64_t>& limbs) override;
    std::vector<uint64_t> get_limbs() const override;

    void step() override;
    bool is_zero() const override;
    uint64_t residue_hash64() const override;
    std::array<uint8_t, 32> residue_hash256() const override;

    size_t num_threads() const noexcept { return pool_.num_threads(); }

private:
    struct SubNttPlan {
        size_t len = 0;
        std::vector<size_t> bitrev;
        std::vector<proth448::Field448> roots_fwd_mont;
        std::vector<proth448::Field448> roots_inv_mont;
    };

    static SubNttPlan build_plan(size_t len);

    void run_1d_ntt(
        proth448::Field448* data,
        const SubNttPlan& plan,
        bool inverse,
        const proth448::Field448* scale_mont) const;

    void carry_fold_sub2();

    preflight::NttParams params_;
    ThreadPool pool_;

    std::vector<proth448::Field448> buf_;
    std::vector<proth448::Field448> tmp_;

    SubNttPlan plan_r_;
    SubNttPlan plan_c_;
    std::vector<proth448::Field448> row_step_fwd_mont_;
    std::vector<proth448::Field448> row_step_inv_mont_;
    proth448::Field448 n_inv_r2_mont_{}; // N^{-1} * R^2 mod q
};

} // namespace llv::engine
