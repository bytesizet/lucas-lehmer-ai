#pragma once

#include "engine/proth_field.hpp"
#include "engine/squaring_engine.hpp"
#include "engine/thread_pool.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace llv::engine {

template <typename Field>
class ProthNttBackend final : public SquaringEngine {
public:
    using Elem = typename Field::Element;

    ProthNttBackend(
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
        std::vector<Elem> roots_fwd_mont;
        std::vector<Elem> roots_inv_mont;
    };

    static SubNttPlan build_plan(size_t len);

    void run_1d_ntt(
        Elem* data,
        const SubNttPlan& plan,
        bool inverse,
        const Elem* scale_mont) const;

    void run_1d_ntt_parallel(
        Elem* data,
        const SubNttPlan& plan,
        bool inverse,
        const Elem* scale_mont);

    void step_1d();

    void carry_fold_sub2();

    preflight::NttParams params_;
    ThreadPool pool_;

    std::vector<Elem> buf_;
    std::vector<Elem> tmp_;

    SubNttPlan plan_r_;
    SubNttPlan plan_c_;
    std::vector<Elem> row_step_fwd_mont_;
    std::vector<Elem> row_step_inv_mont_;
    Elem n_inv_r2_mont_{}; // N^{-1} * R^2 mod q
};

using Proth448NttBackend = ProthNttBackend<Proth448>;
using Proth832NttBackend = ProthNttBackend<Proth832>;

extern template class ProthNttBackend<Proth448>;
extern template class ProthNttBackend<Proth832>;

} // namespace llv::engine
