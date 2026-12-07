#include "engine/proth448_ntt_backend.hpp"
#include "engine/hash.hpp"
#include "engine/transpose.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <stdexcept>

namespace llv::engine {

namespace {

using proth448::Field448;

// 256-bit (4-word) helpers for base-2^b limbs (1 <= b <= 216).
using Limb256 = std::array<uint64_t, 4>;

inline Limb256 mask_bits_256(uint32_t bits) noexcept {
    Limb256 m{};
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t lo = i * 64;
        if (bits <= lo) {
            m[i] = 0ULL;
        } else if (bits >= lo + 64) {
            m[i] = ~0ULL;
        } else {
            m[i] = (1ULL << (bits - lo)) - 1ULL;
        }
    }
    return m;
}

inline void shr_512_to_512(const uint64_t in[8], uint32_t shift, uint64_t out[8]) noexcept {
    const uint32_t ws = shift / 64;
    const uint32_t bs = shift % 64;
    for (uint32_t i = 0; i < 8; ++i) {
        if (i + ws >= 8) {
            out[i] = 0ULL;
        } else if (bs == 0) {
            out[i] = in[i + ws];
        } else {
            const uint64_t lo = in[i + ws] >> bs;
            const uint64_t hi = (i + ws + 1 < 8) ? (in[i + ws + 1] << (64 - bs)) : 0ULL;
            out[i] = lo | hi;
        }
    }
}

inline Limb256 shr_256(const Limb256& in, uint32_t shift) noexcept {
    Limb256 out{};
    const uint32_t ws = shift / 64;
    const uint32_t bs = shift % 64;
    for (uint32_t i = 0; i < 4; ++i) {
        if (i + ws >= 4) {
            out[i] = 0ULL;
        } else if (bs == 0) {
            out[i] = in[i + ws];
        } else {
            const uint64_t lo = in[i + ws] >> bs;
            const uint64_t hi = (i + ws + 1 < 4) ? (in[i + ws + 1] << (64 - bs)) : 0ULL;
            out[i] = lo | hi;
        }
    }
    return out;
}

inline Limb256 shl_256(const Limb256& in, uint32_t shift) noexcept {
    Limb256 out{};
    const uint32_t ws = shift / 64;
    const uint32_t bs = shift % 64;
    for (uint32_t i = 0; i < 4; ++i) {
        if (i < ws) {
            out[i] = 0ULL;
        } else if (bs == 0) {
            out[i] = in[i - ws];
        } else {
            const uint64_t hi = in[i - ws] << bs;
            const uint64_t lo = (i > ws) ? (in[i - ws - 1] >> (64 - bs)) : 0ULL;
            out[i] = hi | lo;
        }
    }
    return out;
}

inline Limb256 and_256(const Limb256& a, const Limb256& b) noexcept {
    return {a[0] & b[0], a[1] & b[1], a[2] & b[2], a[3] & b[3]};
}

inline Limb256 or_256(const Limb256& a, const Limb256& b) noexcept {
    return {a[0] | b[0], a[1] | b[1], a[2] | b[2], a[3] | b[3]};
}

inline bool eq_256(const Limb256& a, const Limb256& b) noexcept {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

inline bool is_zero_256(const Limb256& a) noexcept {
    return (a[0] | a[1] | a[2] | a[3]) == 0ULL;
}

inline Limb256 add_256(const Limb256& a, const Limb256& b) noexcept {
    Limb256 out{};
    uint64_t carry = 0;
    for (int i = 0; i < 4; ++i) {
        const unsigned __int128 s =
            static_cast<unsigned __int128>(a[i]) + b[i] + carry;
        out[i] = static_cast<uint64_t>(s);
        carry = static_cast<uint64_t>(s >> 64);
    }
    return out;
}

inline Limb256 add_u64_256(const Limb256& a, uint64_t v) noexcept {
    Limb256 out{};
    uint64_t carry = v;
    for (int i = 0; i < 4; ++i) {
        const unsigned __int128 s = static_cast<unsigned __int128>(a[i]) + carry;
        out[i] = static_cast<uint64_t>(s);
        carry = static_cast<uint64_t>(s >> 64);
    }
    return out;
}

inline Limb256 load_256(const Field448& f) noexcept {
    return {f.w[0], f.w[1], f.w[2], f.w[3]};
}

inline void store_256(Field448& f, const Limb256& v) noexcept {
    f.w[0] = v[0];
    f.w[1] = v[1];
    f.w[2] = v[2];
    f.w[3] = v[3];
    f.w[4] = 0ULL;
    f.w[5] = 0ULL;
    f.w[6] = 0ULL;
    f.w[7] = 0ULL;
}

} // namespace

Proth448NttBackend::SubNttPlan Proth448NttBackend::build_plan(size_t len) {
    SubNttPlan plan;
    plan.len = len;
    plan.bitrev.resize(len);
    const int log2_len = std::countr_zero(len);
    for (size_t i = 0; i < len; ++i) {
        size_t rev = 0;
        for (int b = 0; b < log2_len; ++b) {
            if ((i >> b) & 1U) {
                rev |= size_t{1} << (log2_len - 1 - b);
            }
        }
        plan.bitrev[i] = rev;
    }

    const size_t half = len / 2;
    plan.roots_fwd_mont.resize(half);
    plan.roots_inv_mont.resize(half);
    if (half > 0) {
        const Field448 w_fwd = proth448::root_of_unity(static_cast<uint64_t>(len));
        const Field448 w_inv = proth448::inv(w_fwd);
        const Field448 w_fwd_mont = proth448::to_mont(w_fwd);
        const Field448 w_inv_mont = proth448::to_mont(w_inv);

        Field448 cur_fwd = proth448::R_MOD_Q;
        Field448 cur_inv = proth448::R_MOD_Q;
        for (size_t i = 0; i < half; ++i) {
            plan.roots_fwd_mont[i] = cur_fwd;
            plan.roots_inv_mont[i] = cur_inv;
            cur_fwd = proth448::mont_mul(cur_fwd, w_fwd_mont);
            cur_inv = proth448::mont_mul(cur_inv, w_inv_mont);
        }
    }

    return plan;
}

Proth448NttBackend::Proth448NttBackend(
    const preflight::NttParams& params,
    size_t num_threads)
    : params_(params),
      pool_(num_threads),
      buf_(params.N, proth448::ZERO),
      tmp_(params.N, proth448::ZERO),
      plan_r_(build_plan(static_cast<size_t>(params.R))),
      plan_c_(build_plan(static_cast<size_t>(params.C))) {
    const size_t R = static_cast<size_t>(params_.R);
    const Field448 n_field{{params_.N, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL}};
    const Field448 n_inv = proth448::inv(n_field);
    // Pre-scale by R^2 mod q so mont_mul(x * R^{-1}, n_inv_r2_mont_) = x * N^{-1} mod q
    n_inv_r2_mont_ = proth448::to_mont(proth448::to_mont(n_inv));

    const Field448 w_n = proth448::root_of_unity(params_.N);
    const Field448 w_n_inv = proth448::inv(w_n);
    const Field448 w_n_mont = proth448::to_mont(w_n);
    const Field448 w_n_inv_mont = proth448::to_mont(w_n_inv);

    row_step_fwd_mont_.resize(R);
    row_step_inv_mont_.resize(R);
    Field448 cur_fwd = proth448::R_MOD_Q;
    Field448 cur_inv = proth448::R_MOD_Q;
    for (size_t r = 0; r < R; ++r) {
        row_step_fwd_mont_[r] = cur_fwd;
        row_step_inv_mont_[r] = cur_inv;
        cur_fwd = proth448::mont_mul(cur_fwd, w_n_mont);
        cur_inv = proth448::mont_mul(cur_inv, w_n_inv_mont);
    }

    set_initial_four();
}

void Proth448NttBackend::set_initial_four() {
    std::fill(buf_.begin(), buf_.end(), proth448::ZERO);
    if (params_.L > 0) {
        buf_[0].w[0] = 4ULL;
    }
}

void Proth448NttBackend::set_limbs(const std::vector<uint64_t>& limbs) {
    const size_t num_u64 = static_cast<size_t>((params_.p + 63ULL) / 64ULL);
    if (limbs.size() != num_u64) {
        throw std::invalid_argument("set_limbs: limb count mismatch");
    }

    std::fill(buf_.begin(), buf_.end(), proth448::ZERO);
    const uint32_t b = params_.limb_bits;
    const size_t L = static_cast<size_t>(params_.L);
    const Limb256 mask_b = mask_bits_256(b);

    // Unpack canonical 64-bit words into L base-2^b limbs
    size_t bit_pos = 0;
    for (size_t j = 0; j < L; ++j) {
        Limb256 v{};
        const uint32_t limb_bits_here =
            (j + 1 < L) ? b : static_cast<uint32_t>(params_.p - static_cast<uint64_t>(L - 1) * b);
        for (uint32_t k = 0; k < limb_bits_here; ) {
            const size_t word_idx = (bit_pos + k) / 64;
            const uint32_t word_off = static_cast<uint32_t>((bit_pos + k) % 64);
            const uint32_t take = std::min<uint32_t>(64U - word_off, limb_bits_here - k);
            const uint64_t chunk_mask = (take == 64U) ? ~0ULL : ((1ULL << take) - 1ULL);
            const uint64_t chunk = (limbs[word_idx] >> word_off) & chunk_mask;

            const uint32_t dst_word = k / 64;
            const uint32_t dst_off = k % 64;
            v[dst_word] |= (chunk << dst_off);
            if (dst_off + take > 64U && dst_word + 1 < 4) {
                v[dst_word + 1] |= (chunk >> (64U - dst_off));
            }
            k += take;
        }
        store_256(buf_[j], and_256(v, mask_b));
        bit_pos += b;
    }
}

std::vector<uint64_t> Proth448NttBackend::get_limbs() const {
    const size_t num_u64 = static_cast<size_t>((params_.p + 63ULL) / 64ULL);
    std::vector<uint64_t> out(num_u64, 0ULL);

    const uint32_t b = params_.limb_bits;
    const size_t L = static_cast<size_t>(params_.L);

    size_t bit_pos = 0;
    for (size_t j = 0; j < L; ++j) {
        const uint32_t limb_bits_here =
            (j + 1 < L) ? b : static_cast<uint32_t>(params_.p - static_cast<uint64_t>(L - 1) * b);
        for (uint32_t k = 0; k < limb_bits_here; ) {
            const uint32_t src_word = k / 64;
            const uint32_t src_off = k % 64;
            const size_t dst_word = (bit_pos + k) / 64;
            const uint32_t dst_off = static_cast<uint32_t>((bit_pos + k) % 64);

            const uint32_t take = std::min<uint32_t>(
                std::min<uint32_t>(64U - src_off, 64U - dst_off),
                limb_bits_here - k);
            const uint64_t chunk_mask = (take == 64U) ? ~0ULL : ((1ULL << take) - 1ULL);
            const uint64_t chunk = (buf_[j].w[src_word] >> src_off) & chunk_mask;
            out[dst_word] |= (chunk << dst_off);
            k += take;
        }
        bit_pos += b;
    }
    return out;
}

void Proth448NttBackend::run_1d_ntt(
    Field448* data,
    const SubNttPlan& plan,
    bool inverse,
    const Field448* scale_mont) const {
    const size_t len = plan.len;

    // Bit-reversal permutation
    for (size_t i = 0; i < len; ++i) {
        const size_t j = plan.bitrev[i];
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    const Field448* roots = inverse ? plan.roots_inv_mont.data() : plan.roots_fwd_mont.data();
    for (size_t half = 1; half < len; half <<= 1) {
        const size_t step_len = half << 1;
        const size_t stride = len / step_len;
        for (size_t i = 0; i < len; i += step_len) {
            for (size_t j = 0; j < half; ++j) {
                const Field448& w = roots[j * stride];
                const Field448 u = data[i + j];
                const Field448 v = proth448::mont_mul(data[i + j + half], w);
                data[i + j] = proth448::add(u, v);
                data[i + j + half] = proth448::sub(u, v);
            }
        }
    }

    if (scale_mont != nullptr) {
        for (size_t i = 0; i < len; ++i) {
            data[i] = proth448::mont_mul(data[i], *scale_mont);
        }
    }
}

void Proth448NttBackend::carry_fold_sub2() {
    const size_t L = static_cast<size_t>(params_.L);
    const uint32_t b = params_.limb_bits;
    const Limb256 mask_b = mask_bits_256(b);
    const size_t conv_len = std::min(buf_.size(), 2 * L);

    // 1. Base-2^b carry propagation across conv_len coefficients
    uint64_t carry[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (size_t i = 0; i < conv_len; ++i) {
        uint64_t sum[8];
        uint64_t c = 0;
        for (int w = 0; w < 8; ++w) {
            const unsigned __int128 s =
                static_cast<unsigned __int128>(buf_[i].w[w]) + carry[w] + c;
            sum[w] = static_cast<uint64_t>(s);
            c = static_cast<uint64_t>(s >> 64);
        }
        const Limb256 low_b = and_256({sum[0], sum[1], sum[2], sum[3]}, mask_b);
        store_256(buf_[i], low_b);
        shr_512_to_512(sum, b, carry);
    }

    // 2. Fold mod (2^p - 1) in-place
    const uint32_t r = static_cast<uint32_t>(params_.p - static_cast<uint64_t>(L - 1) * b);
    const Limb256 mask_r = mask_bits_256(r);

    uint64_t add_carry = 0;
    for (size_t j = 0; j < L; ++j) {
        const Limb256 bj = load_256(buf_[j]);
        const Limb256 low_j = (j + 1 < L) ? bj : and_256(bj, mask_r);

        const Limb256 lo_src = load_256(buf_[L - 1 + j]);
        const Limb256 lo_part = shr_256(lo_src, r);
        const Limb256 hi_src = (L + j < conv_len) ? load_256(buf_[L + j]) : Limb256{};
        const Limb256 hi_part = shl_256(and_256(hi_src, mask_r), b - r);
        const Limb256 high_j = and_256(or_256(lo_part, hi_part), mask_b);

        const Limb256 sum = add_u64_256(add_256(low_j, high_j), add_carry);
        store_256(buf_[j], and_256(sum, mask_b));
        const Limb256 next_c = shr_256(sum, b);
        add_carry = next_c[0];
    }

    if (conv_len > L) {
        std::fill(
            buf_.begin() + static_cast<std::ptrdiff_t>(L),
            buf_.begin() + static_cast<std::ptrdiff_t>(conv_len),
            proth448::ZERO);
    }

    // Wrap any overflow above bit p back into bit 0
    {
        const Limb256 top_over = shr_256(load_256(buf_[L - 1]), r);
        Limb256 carry_limb{};
        carry_limb[0] = add_carry;
        Limb256 extra = add_256(top_over, shl_256(carry_limb, b - r));
        store_256(buf_[L - 1], and_256(load_256(buf_[L - 1]), mask_r));

        for (size_t j = 0; j < L && !is_zero_256(extra); ++j) {
            const Limb256 sum = add_256(load_256(buf_[j]), extra);
            store_256(buf_[j], and_256(sum, mask_b));
            extra = shr_256(sum, b);
        }

        const Limb256 top_over2 = shr_256(load_256(buf_[L - 1]), r);
        if (!is_zero_256(extra) || !is_zero_256(top_over2)) {
            Limb256 wrap = add_256(top_over2, shl_256(extra, b - r));
            store_256(buf_[L - 1], and_256(load_256(buf_[L - 1]), mask_r));
            for (size_t j = 0; j < L && !is_zero_256(wrap); ++j) {
                const Limb256 sum = add_256(load_256(buf_[j]), wrap);
                store_256(buf_[j], and_256(sum, mask_b));
                wrap = shr_256(sum, b);
            }
        }
    }

    // 3. Canonicalize 2^p - 1 -> 0 before subtracting 2
    bool all_ones = eq_256(load_256(buf_[L - 1]), mask_r);
    if (all_ones) {
        for (size_t j = 0; j + 1 < L; ++j) {
            if (!eq_256(load_256(buf_[j]), mask_b)) {
                all_ones = false;
                break;
            }
        }
        if (all_ones) {
            std::fill(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(L), proth448::ZERO);
        }
    }

    // 4. Subtract 2 mod (2^p - 1)
    bool upper_zero = true;
    for (size_t j = 1; j < L; ++j) {
        if (!is_zero_256(load_256(buf_[j]))) {
            upper_zero = false;
            break;
        }
    }

    if (upper_zero && buf_[0].w[1] == 0ULL && buf_[0].w[2] == 0ULL && buf_[0].w[3] == 0ULL && buf_[0].w[0] < 2ULL) {
        const uint64_t v = buf_[0].w[0];
        const uint64_t sub_amt = 2ULL - v;
        if (L == 1) {
            Limb256 res = mask_r;
            res[0] -= sub_amt;
            store_256(buf_[0], res);
        } else {
            Limb256 res = mask_b;
            res[0] -= sub_amt;
            store_256(buf_[0], res);
            for (size_t j = 1; j + 1 < L; ++j) {
                store_256(buf_[j], mask_b);
            }
            store_256(buf_[L - 1], mask_r);
        }
    } else {
        uint64_t borrow = 2ULL;
        for (size_t j = 0; j < L && borrow > 0; ++j) {
            Limb256 cur = load_256(buf_[j]);
            if (cur[1] != 0ULL || cur[2] != 0ULL || cur[3] != 0ULL || cur[0] >= borrow) {
                uint64_t bw = borrow;
                for (int w = 0; w < 4 && bw > 0; ++w) {
                    const uint64_t prev = cur[w];
                    cur[w] = prev - bw;
                    bw = (prev < bw) ? 1ULL : 0ULL;
                }
                store_256(buf_[j], cur);
                borrow = 0;
            } else {
                // cur < borrow (only possible when cur in {0, 1} and borrow in {1, 2}):
                // cur + 2^b - borrow = (mask_b + 1) + cur - borrow
                const uint64_t diff = borrow - cur[0];
                Limb256 res = mask_b;
                res[0] -= (diff - 1ULL);
                store_256(buf_[j], res);
                borrow = 1ULL;
            }
        }
    }
}

void Proth448NttBackend::step() {
    const size_t R = static_cast<size_t>(params_.R);
    const size_t C = static_cast<size_t>(params_.C);

    // 1. Transpose R x C -> C x R
    transpose_blocked(buf_.data(), tmp_.data(), R, C, pool_);

    // 2. Column forward NTTs (C rows of length R)
    pool_.parallel_for(C, [&](size_t c_begin, size_t c_end) {
        for (size_t c = c_begin; c < c_end; ++c) {
            run_1d_ntt(tmp_.data() + c * R, plan_r_, false, nullptr);
        }
    });

    // 3. Transpose C x R -> R x C
    transpose_blocked(tmp_.data(), buf_.data(), C, R, pool_);

    // 4. Twiddle multiply + Row forward NTT + Pointwise squaring + Row inverse NTT + Inverse twiddle
    pool_.parallel_for(R, [&](size_t r_begin, size_t r_end) {
        for (size_t r = r_begin; r < r_end; ++r) {
            Field448* row = buf_.data() + r * C;

            // Twiddle multiply by w_N^(r*c)
            const Field448& step_fwd = row_step_fwd_mont_[r];
            Field448 w = proth448::R_MOD_Q;
            for (size_t c = 0; c < C; ++c) {
                row[c] = proth448::mont_mul(row[c], w);
                w = proth448::mont_mul(w, step_fwd);
            }

            // Forward NTT of length C
            run_1d_ntt(row, plan_c_, false, nullptr);

            // Pointwise squaring: mont_mul(x, x) = x^2 * R^{-1} mod q
            for (size_t c = 0; c < C; ++c) {
                row[c] = proth448::mont_mul(row[c], row[c]);
            }

            // Inverse NTT of length C
            run_1d_ntt(row, plan_c_, true, nullptr);

            // Inverse twiddle multiply by w_N^(-r*c)
            const Field448& step_inv = row_step_inv_mont_[r];
            Field448 wi = proth448::R_MOD_Q;
            for (size_t c = 0; c < C; ++c) {
                row[c] = proth448::mont_mul(row[c], wi);
                wi = proth448::mont_mul(wi, step_inv);
            }
        }
    });

    // 5. Transpose R x C -> C x R
    transpose_blocked(buf_.data(), tmp_.data(), R, C, pool_);

    // 6. Column inverse NTTs (C rows of length R) scaled by N^{-1} * R^2 mod q
    pool_.parallel_for(C, [&](size_t c_begin, size_t c_end) {
        for (size_t c = c_begin; c < c_end; ++c) {
            run_1d_ntt(tmp_.data() + c * R, plan_r_, true, &n_inv_r2_mont_);
        }
    });

    // 7. Transpose C x R -> R x C
    transpose_blocked(tmp_.data(), buf_.data(), C, R, pool_);

    // 8. Carry propagation, mod (2^p - 1) fold, -2 borrow wrap, and zeroing
    carry_fold_sub2();
}

bool Proth448NttBackend::is_zero() const {
    const size_t L = static_cast<size_t>(params_.L);
    bool all_zero = true;
    for (size_t j = 0; j < L; ++j) {
        if (!is_zero_256(load_256(buf_[j]))) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        return true;
    }

    const uint32_t b = params_.limb_bits;
    const Limb256 mask_b = mask_bits_256(b);
    const uint32_t r = static_cast<uint32_t>(params_.p - static_cast<uint64_t>(L - 1) * b);
    const Limb256 mask_r = mask_bits_256(r);

    if (!eq_256(load_256(buf_[L - 1]), mask_r)) {
        return false;
    }
    for (size_t j = 0; j + 1 < L; ++j) {
        if (!eq_256(load_256(buf_[j]), mask_b)) {
            return false;
        }
    }
    return true;
}

uint64_t Proth448NttBackend::residue_hash64() const {
    const auto limbs = get_limbs();
    return hash::fnv1a_64(std::span<const uint64_t>(limbs.data(), limbs.size()));
}

std::array<uint8_t, 32> Proth448NttBackend::residue_hash256() const {
    const auto limbs = get_limbs();
    return hash::sha256_limbs(std::span<const uint64_t>(limbs.data(), limbs.size()));
}

} // namespace llv::engine
