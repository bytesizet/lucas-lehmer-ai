#include "engine/avx_ntt_backend.hpp"
#include "engine/goldilocks.hpp"
#include "engine/hash.hpp"
#include "engine/scalar_ntt_backend.hpp"
#include "engine/transpose.hpp"

#include <algorithm>
#include <immintrin.h>
#include <stdexcept>

namespace llv::engine {

namespace {

bool detect_avx2() noexcept {
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_cpu_supports("avx2");
#else
    return false;
#endif
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("avx2")))
inline __m256i avx2_add(__m256i a, __m256i b) noexcept {
    const __m256i sign_bit = _mm256_set1_epi64x(static_cast<int64_t>(0x8000000000000000ULL));
    const __m256i eps = _mm256_set1_epi64x(static_cast<int64_t>(goldilocks::EPSILON));
    const __m256i q_vec = _mm256_set1_epi64x(static_cast<int64_t>(goldilocks::Q));

    const __m256i sum = _mm256_add_epi64(a, b);
    const __m256i ovf = _mm256_cmpgt_epi64(
        _mm256_xor_si256(a, sign_bit),
        _mm256_xor_si256(sum, sign_bit));
    const __m256i res1 = _mm256_add_epi64(sum, _mm256_and_si256(ovf, eps));
    const __m256i ovf2 = _mm256_cmpgt_epi64(
        _mm256_xor_si256(sum, sign_bit),
        _mm256_xor_si256(res1, sign_bit));
    const __m256i res2 = _mm256_add_epi64(res1, _mm256_and_si256(ovf2, eps));

    const __m256i lt_q = _mm256_cmpgt_epi64(
        _mm256_xor_si256(q_vec, sign_bit),
        _mm256_xor_si256(res2, sign_bit));
    return _mm256_sub_epi64(res2, _mm256_andnot_si256(lt_q, q_vec));
}

__attribute__((target("avx2")))
inline __m256i avx2_sub(__m256i a, __m256i b) noexcept {
    const __m256i sign_bit = _mm256_set1_epi64x(static_cast<int64_t>(0x8000000000000000ULL));
    const __m256i eps = _mm256_set1_epi64x(static_cast<int64_t>(goldilocks::EPSILON));
    const __m256i q_vec = _mm256_set1_epi64x(static_cast<int64_t>(goldilocks::Q));

    const __m256i diff = _mm256_sub_epi64(a, b);
    const __m256i und = _mm256_cmpgt_epi64(
        _mm256_xor_si256(b, sign_bit),
        _mm256_xor_si256(a, sign_bit));
    const __m256i res1 = _mm256_sub_epi64(diff, _mm256_and_si256(und, eps));
    const __m256i und2 = _mm256_and_si256(
        und,
        _mm256_cmpgt_epi64(
            _mm256_xor_si256(res1, sign_bit),
            _mm256_xor_si256(diff, sign_bit)));
    const __m256i res2 = _mm256_sub_epi64(res1, _mm256_and_si256(und2, eps));

    const __m256i lt_q = _mm256_cmpgt_epi64(
        _mm256_xor_si256(q_vec, sign_bit),
        _mm256_xor_si256(res2, sign_bit));
    return _mm256_sub_epi64(res2, _mm256_andnot_si256(lt_q, q_vec));
}

__attribute__((target("avx2")))
inline __m256i avx2_mul(__m256i a, __m256i b) noexcept {
    const __m256i sign_bit = _mm256_set1_epi64x(static_cast<int64_t>(0x8000000000000000ULL));
    const __m256i eps = _mm256_set1_epi64x(static_cast<int64_t>(goldilocks::EPSILON));
    const __m256i q_vec = _mm256_set1_epi64x(static_cast<int64_t>(goldilocks::Q));
    const __m256i mask32 = _mm256_set1_epi64x(0xFFFFFFFFLL);

    const __m256i a_hi = _mm256_srli_epi64(a, 32);
    const __m256i b_hi = _mm256_srli_epi64(b, 32);

    const __m256i p_ll = _mm256_mul_epu32(a, b);
    const __m256i p_lh = _mm256_mul_epu32(a, b_hi);
    const __m256i p_hl = _mm256_mul_epu32(a_hi, b);
    const __m256i p_hh = _mm256_mul_epu32(a_hi, b_hi);

    const __m256i mid = _mm256_add_epi64(p_lh, p_hl);
    const __m256i cmp_mid = _mm256_cmpgt_epi64(
        _mm256_xor_si256(p_lh, sign_bit),
        _mm256_xor_si256(mid, sign_bit));
    const __m256i mid_carry = _mm256_and_si256(cmp_mid, _mm256_set1_epi64x(1LL << 32));

    const __m256i mid_lo = _mm256_slli_epi64(mid, 32);
    const __m256i lo = _mm256_add_epi64(p_ll, mid_lo);
    const __m256i cmp_lo = _mm256_cmpgt_epi64(
        _mm256_xor_si256(p_ll, sign_bit),
        _mm256_xor_si256(lo, sign_bit));
    const __m256i lo_carry = _mm256_srli_epi64(cmp_lo, 63);

    const __m256i mid_hi = _mm256_srli_epi64(mid, 32);
    const __m256i hi = _mm256_add_epi64(
        _mm256_add_epi64(p_hh, mid_hi),
        _mm256_add_epi64(mid_carry, lo_carry));

    const __m256i x1 = _mm256_and_si256(hi, mask32);
    const __m256i x2 = _mm256_srli_epi64(hi, 32);

    const __m256i lt1 = _mm256_cmpgt_epi64(
        _mm256_xor_si256(x2, sign_bit),
        _mm256_xor_si256(lo, sign_bit));
    const __m256i diff_raw = _mm256_sub_epi64(lo, x2);
    const __m256i diff = _mm256_sub_epi64(diff_raw, _mm256_and_si256(lt1, eps));

    const __m256i prod = _mm256_sub_epi64(_mm256_slli_epi64(x1, 32), x1);
    const __m256i sum = _mm256_add_epi64(diff, prod);
    const __m256i ovf = _mm256_cmpgt_epi64(
        _mm256_xor_si256(diff, sign_bit),
        _mm256_xor_si256(sum, sign_bit));
    const __m256i res1 = _mm256_add_epi64(sum, _mm256_and_si256(ovf, eps));

    const __m256i lt_q = _mm256_cmpgt_epi64(
        _mm256_xor_si256(q_vec, sign_bit),
        _mm256_xor_si256(res1, sign_bit));
    return _mm256_sub_epi64(res1, _mm256_andnot_si256(lt_q, q_vec));
}

__attribute__((target("avx2")))
void ntt_butterfly_avx2_range(
    uint64_t* block,
    size_t half,
    size_t j_begin,
    size_t j_end,
    const uint64_t* roots,
    size_t stride) noexcept {
    size_t j = j_begin;
    for (; j + 4 <= j_end; j += 4) {
        const __m256i w = _mm256_set_epi64x(
            static_cast<int64_t>(roots[(j + 3) * stride]),
            static_cast<int64_t>(roots[(j + 2) * stride]),
            static_cast<int64_t>(roots[(j + 1) * stride]),
            static_cast<int64_t>(roots[(j + 0) * stride]));
        const __m256i u = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(block + j));
        const __m256i x = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(block + j + half));
        const __m256i v = avx2_mul(x, w);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(block + j), avx2_add(u, v));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(block + j + half), avx2_sub(u, v));
    }
    for (; j < j_end; ++j) {
        const uint64_t w = roots[j * stride];
        const uint64_t u = block[j];
        const uint64_t v = goldilocks::mul(block[j + half], w);
        block[j] = goldilocks::add(u, v);
        block[j + half] = goldilocks::sub(u, v);
    }
}

__attribute__((target("avx2")))
void ntt_stage_avx2(
    uint64_t* a,
    size_t len_total,
    size_t half,
    const uint64_t* roots,
    size_t stride) noexcept {
    const size_t len = half << 1;
    for (size_t i = 0; i < len_total; i += len) {
        ntt_butterfly_avx2_range(a + i, half, 0, half, roots, stride);
    }
}
#endif

} // namespace

AvxNttBackend::SubNttPlan AvxNttBackend::build_plan(size_t len) {
    SubNttPlan plan;
    plan.len = len;
    plan.bitrev.resize(len);
    for (size_t i = 0; i < len; ++i) {
        size_t rev = 0;
        size_t x = i;
        for (size_t b = 1; b < len; b <<= 1) {
            rev = (rev << 1) | (x & 1U);
            x >>= 1;
        }
        plan.bitrev[i] = rev;
    }

    const size_t half = len / 2;
    plan.roots_fwd.resize(half);
    plan.roots_inv.resize(half);
    if (len >= 2) {
        const uint64_t w_fwd = goldilocks::root_of_unity(len);
        const uint64_t w_inv = goldilocks::inv(w_fwd);
        uint64_t cf = 1ULL;
        uint64_t ci = 1ULL;
        for (size_t i = 0; i < half; ++i) {
            plan.roots_fwd[i] = cf;
            plan.roots_inv[i] = ci;
            cf = goldilocks::mul(cf, w_fwd);
            ci = goldilocks::mul(ci, w_inv);
        }
    }
    return plan;
}

AvxNttBackend::AvxNttBackend(
    const preflight::NttParams& params,
    size_t num_threads,
    bool allow_avx2)
    : params_(params),
      pool_(num_threads),
      use_avx2_(allow_avx2 && detect_avx2()),
      buf_(params.N, 0ULL),
      tmp_(params.R > 1 ? params.N : 0ULL, 0ULL),
      plan_r_(params.R > 1 ? build_plan(static_cast<size_t>(params.R)) : SubNttPlan{}),
      plan_c_(build_plan(static_cast<size_t>(params.C))) {
    const uint64_t N = params_.N;
    const size_t R = static_cast<size_t>(params_.R);
    n_inv_ = goldilocks::inv(N);

    if (R > 1) {
        const uint64_t w_n = goldilocks::root_of_unity(N);
        const uint64_t w_n_inv = goldilocks::inv(w_n);
        row_step_fwd_.resize(R);
        row_step_inv_.resize(R);
        uint64_t cf = 1ULL;
        uint64_t ci = 1ULL;
        for (size_t r = 0; r < R; ++r) {
            row_step_fwd_[r] = cf;
            row_step_inv_[r] = ci;
            cf = goldilocks::mul(cf, w_n);
            ci = goldilocks::mul(ci, w_n_inv);
        }
    }

    set_initial_four();
}

void AvxNttBackend::set_initial_four() {
    std::fill(buf_.begin(), buf_.end(), 0ULL);
    if (params_.L > 0) {
        buf_[0] = 4ULL;
    }
}

void AvxNttBackend::set_limbs(const std::vector<uint64_t>& limbs) {
    if (limbs.size() != params_.L) {
        throw std::invalid_argument("set_limbs: limb count mismatch");
    }
    std::copy(limbs.begin(), limbs.end(), buf_.begin());
    std::fill(buf_.begin() + static_cast<std::ptrdiff_t>(params_.L), buf_.end(), 0ULL);
}

std::vector<uint64_t> AvxNttBackend::get_limbs() const {
    return std::vector<uint64_t>(
        buf_.begin(),
        buf_.begin() + static_cast<std::ptrdiff_t>(params_.L));
}

void AvxNttBackend::run_1d_ntt(
    uint64_t* a,
    const SubNttPlan& plan,
    bool inverse,
    uint64_t scale) const {
    const size_t M = plan.len;
    if (M <= 1) {
        if (M == 1 && scale != 1ULL) {
            a[0] = goldilocks::mul(a[0], scale);
        }
        return;
    }

    for (size_t i = 0; i < M; ++i) {
        const size_t j = plan.bitrev[i];
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }

    const uint64_t* roots = inverse ? plan.roots_inv.data() : plan.roots_fwd.data();
    for (size_t half = 1; half < M; half <<= 1) {
        const size_t len = half << 1;
        const size_t stride = M / len;
#if defined(__GNUC__) || defined(__clang__)
        if (use_avx2_ && half >= 4) {
            ntt_stage_avx2(a, M, half, roots, stride);
            continue;
        }
#endif
        for (size_t i = 0; i < M; i += len) {
            for (size_t j = 0; j < half; ++j) {
                const uint64_t w = roots[j * stride];
                const uint64_t u = a[i + j];
                const uint64_t v = goldilocks::mul(a[i + j + half], w);
                a[i + j] = goldilocks::add(u, v);
                a[i + j + half] = goldilocks::sub(u, v);
            }
        }
    }

    if (scale != 1ULL) {
        for (size_t i = 0; i < M; ++i) {
            a[i] = goldilocks::mul(a[i], scale);
        }
    }
}

void AvxNttBackend::run_1d_ntt_parallel(
    uint64_t* a,
    const SubNttPlan& plan,
    bool inverse,
    uint64_t scale) {
    const size_t M = plan.len;
    if (pool_.num_threads() == 1 || M <= 1) {
        run_1d_ntt(a, plan, inverse, scale);
        return;
    }

    pool_.parallel_for(M, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const size_t j = plan.bitrev[i];
            if (i < j) {
                std::swap(a[i], a[j]);
            }
        }
    });

    const uint64_t* roots = inverse ? plan.roots_inv.data() : plan.roots_fwd.data();
    const size_t nthreads = pool_.num_threads();
    for (size_t half = 1; half < M; half <<= 1) {
        const size_t len = half << 1;
        const size_t num_blocks = M / len;
        const size_t stride = M / len;

        if (num_blocks >= nthreads) {
            pool_.parallel_for(num_blocks, [&](size_t b_begin, size_t b_end) {
                for (size_t b = b_begin; b < b_end; ++b) {
                    uint64_t* block = a + b * len;
#if defined(__GNUC__) || defined(__clang__)
                    if (use_avx2_ && half >= 4) {
                        ntt_butterfly_avx2_range(block, half, 0, half, roots, stride);
                        continue;
                    }
#endif
                    for (size_t j = 0; j < half; ++j) {
                        const uint64_t w = roots[j * stride];
                        const uint64_t u = block[j];
                        const uint64_t v = goldilocks::mul(block[j + half], w);
                        block[j] = goldilocks::add(u, v);
                        block[j + half] = goldilocks::sub(u, v);
                    }
                }
            });
        } else {
            pool_.parallel_for(half, [&](size_t j_begin, size_t j_end) {
                for (size_t i = 0; i < M; i += len) {
                    uint64_t* block = a + i;
#if defined(__GNUC__) || defined(__clang__)
                    if (use_avx2_ && (j_end - j_begin) >= 4) {
                        ntt_butterfly_avx2_range(block, half, j_begin, j_end, roots, stride);
                        continue;
                    }
#endif
                    for (size_t j = j_begin; j < j_end; ++j) {
                        const uint64_t w = roots[j * stride];
                        const uint64_t u = block[j];
                        const uint64_t v = goldilocks::mul(block[j + half], w);
                        block[j] = goldilocks::add(u, v);
                        block[j + half] = goldilocks::sub(u, v);
                    }
                }
            });
        }
    }

    if (scale != 1ULL) {
        pool_.parallel_for(M, [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                a[i] = goldilocks::mul(a[i], scale);
            }
        });
    }
}

void AvxNttBackend::step_1d() {
    const size_t N = static_cast<size_t>(params_.N);
    run_1d_ntt_parallel(buf_.data(), plan_c_, false, 1ULL);
    pool_.parallel_for(N, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            buf_[i] = goldilocks::mul(buf_[i], buf_[i]);
        }
    });
    run_1d_ntt_parallel(buf_.data(), plan_c_, true, n_inv_);
    ScalarNttBackend::carry_fold_sub2(params_, buf_);
}

void AvxNttBackend::step() {
    if (params_.R == 1) {
        step_1d();
        return;
    }

    const size_t R = static_cast<size_t>(params_.R);
    const size_t C = static_cast<size_t>(params_.C);

    // 1. Transpose R x C -> C x R
    transpose_blocked(buf_.data(), tmp_.data(), R, C, pool_);

    // 2. Column forward NTTs (C rows of length R)
    pool_.parallel_for(C, [&](size_t c_begin, size_t c_end) {
        for (size_t c = c_begin; c < c_end; ++c) {
            run_1d_ntt(tmp_.data() + c * R, plan_r_, false, 1ULL);
        }
    });

    // 3. Transpose C x R -> R x C
    transpose_blocked(tmp_.data(), buf_.data(), C, R, pool_);

    // 4. Twiddle multiply + Row forward NTT + Fused pointwise squaring + Row inverse NTT + Inverse twiddle
    pool_.parallel_for(R, [&](size_t r_begin, size_t r_end) {
        for (size_t r = r_begin; r < r_end; ++r) {
            uint64_t* row = buf_.data() + r * C;

            // Twiddle multiply by w_N^(r*c)
            const uint64_t step_fwd = row_step_fwd_[r];
            uint64_t w = 1ULL;
            for (size_t c = 0; c < C; ++c) {
                row[c] = goldilocks::mul(row[c], w);
                w = goldilocks::mul(w, step_fwd);
            }

            // Forward NTT of length C
            run_1d_ntt(row, plan_c_, false, 1ULL);

            // Fused pointwise squaring in L1 cache
            for (size_t c = 0; c < C; ++c) {
                row[c] = goldilocks::mul(row[c], row[c]);
            }

            // Inverse NTT of length C
            run_1d_ntt(row, plan_c_, true, 1ULL);

            // Inverse twiddle multiply by w_N^(-r*c)
            const uint64_t step_inv = row_step_inv_[r];
            uint64_t wi = 1ULL;
            for (size_t c = 0; c < C; ++c) {
                row[c] = goldilocks::mul(row[c], wi);
                wi = goldilocks::mul(wi, step_inv);
            }
        }
    });

    // 5. Transpose R x C -> C x R
    transpose_blocked(buf_.data(), tmp_.data(), R, C, pool_);

    // 6. Column inverse NTTs (C rows of length R) scaled by 1/N
    pool_.parallel_for(C, [&](size_t c_begin, size_t c_end) {
        for (size_t c = c_begin; c < c_end; ++c) {
            run_1d_ntt(tmp_.data() + c * R, plan_r_, true, n_inv_);
        }
    });

    // 7. Transpose C x R -> R x C
    transpose_blocked(tmp_.data(), buf_.data(), C, R, pool_);

    // 8. Carry propagation, mod (2^p - 1) fold, -2 borrow wrap, and fused zeroing
    ScalarNttBackend::carry_fold_sub2(params_, buf_);
}

bool AvxNttBackend::is_zero() const {
    const size_t L = static_cast<size_t>(params_.L);
    bool all_zero = true;
    for (size_t j = 0; j < L; ++j) {
        if (buf_[j] != 0ULL) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        return true;
    }

    const uint32_t b = params_.limb_bits;
    const uint64_t mask_b = (1ULL << b) - 1ULL;
    const uint32_t r = static_cast<uint32_t>(params_.p - static_cast<uint64_t>(L - 1) * b);
    const uint64_t mask_r = (1ULL << r) - 1ULL;

    if (buf_[L - 1] != mask_r) {
        return false;
    }
    for (size_t j = 0; j + 1 < L; ++j) {
        if (buf_[j] != mask_b) {
            return false;
        }
    }
    return true;
}

uint64_t AvxNttBackend::residue_hash64() const {
    return hash::fnv1a_64(std::span<const uint64_t>(buf_.data(), static_cast<size_t>(params_.L)));
}

std::array<uint8_t, 32> AvxNttBackend::residue_hash256() const {
    return hash::sha256_limbs(std::span<const uint64_t>(buf_.data(), static_cast<size_t>(params_.L)));
}

} // namespace llv::engine
