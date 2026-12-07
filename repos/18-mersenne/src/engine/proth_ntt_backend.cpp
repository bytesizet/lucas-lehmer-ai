#include "engine/proth_ntt_backend.hpp"
#include "engine/hash.hpp"
#include "engine/transpose.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <stdexcept>

namespace llv::engine {

namespace {

template <size_t LimbWords>
using Limb = std::array<uint64_t, LimbWords>;

template <size_t LimbWords>
inline Limb<LimbWords> mask_bits(uint32_t bits) noexcept {
    Limb<LimbWords> m{};
    for (uint32_t i = 0; i < LimbWords; ++i) {
        const uint32_t lo = i * 64U;
        if (bits <= lo) {
            m[i] = 0ULL;
        } else if (bits >= lo + 64U) {
            m[i] = ~0ULL;
        } else {
            m[i] = (1ULL << (bits - lo)) - 1ULL;
        }
    }
    return m;
}

template <size_t Words>
inline void shr_words(const uint64_t in[Words], uint32_t shift, uint64_t out[Words]) noexcept {
    const uint32_t ws = shift / 64U;
    const uint32_t bs = shift % 64U;
    for (uint32_t i = 0; i < Words; ++i) {
        if (i + ws >= Words) {
            out[i] = 0ULL;
        } else if (bs == 0U) {
            out[i] = in[i + ws];
        } else {
            const uint64_t lo = in[i + ws] >> bs;
            const uint64_t hi = (i + ws + 1U < Words) ? (in[i + ws + 1U] << (64U - bs)) : 0ULL;
            out[i] = lo | hi;
        }
    }
}

template <size_t LimbWords>
inline Limb<LimbWords> shr_limb(const Limb<LimbWords>& in, uint32_t shift) noexcept {
    Limb<LimbWords> out{};
    const uint32_t ws = shift / 64U;
    const uint32_t bs = shift % 64U;
    for (uint32_t i = 0; i < LimbWords; ++i) {
        if (i + ws >= LimbWords) {
            out[i] = 0ULL;
        } else if (bs == 0U) {
            out[i] = in[i + ws];
        } else {
            const uint64_t lo = in[i + ws] >> bs;
            const uint64_t hi = (i + ws + 1U < LimbWords) ? (in[i + ws + 1U] << (64U - bs)) : 0ULL;
            out[i] = lo | hi;
        }
    }
    return out;
}

template <size_t LimbWords>
inline Limb<LimbWords> shl_limb(const Limb<LimbWords>& in, uint32_t shift) noexcept {
    Limb<LimbWords> out{};
    const uint32_t ws = shift / 64U;
    const uint32_t bs = shift % 64U;
    for (uint32_t i = 0; i < LimbWords; ++i) {
        if (i < ws) {
            out[i] = 0ULL;
        } else if (bs == 0U) {
            out[i] = in[i - ws];
        } else {
            const uint64_t hi = in[i - ws] << bs;
            const uint64_t lo = (i > ws) ? (in[i - ws - 1U] >> (64U - bs)) : 0ULL;
            out[i] = hi | lo;
        }
    }
    return out;
}

template <size_t LimbWords>
inline Limb<LimbWords> and_limb(const Limb<LimbWords>& a, const Limb<LimbWords>& b) noexcept {
    Limb<LimbWords> out{};
    for (size_t i = 0; i < LimbWords; ++i) {
        out[i] = a[i] & b[i];
    }
    return out;
}

template <size_t LimbWords>
inline Limb<LimbWords> or_limb(const Limb<LimbWords>& a, const Limb<LimbWords>& b) noexcept {
    Limb<LimbWords> out{};
    for (size_t i = 0; i < LimbWords; ++i) {
        out[i] = a[i] | b[i];
    }
    return out;
}

template <size_t LimbWords>
inline bool eq_limb(const Limb<LimbWords>& a, const Limb<LimbWords>& b) noexcept {
    for (size_t i = 0; i < LimbWords; ++i) {
        if (a[i] != b[i]) return false;
    }
    return true;
}

template <size_t LimbWords>
inline bool is_zero_limb(const Limb<LimbWords>& a) noexcept {
    uint64_t acc = 0ULL;
    for (size_t i = 0; i < LimbWords; ++i) {
        acc |= a[i];
    }
    return acc == 0ULL;
}

template <size_t LimbWords>
inline Limb<LimbWords> add_limb(const Limb<LimbWords>& a, const Limb<LimbWords>& b) noexcept {
    Limb<LimbWords> out{};
    uint64_t carry = 0;
    for (size_t i = 0; i < LimbWords; ++i) {
        const unsigned __int128 s =
            static_cast<unsigned __int128>(a[i]) + b[i] + carry;
        out[i] = static_cast<uint64_t>(s);
        carry = static_cast<uint64_t>(s >> 64);
    }
    return out;
}

template <size_t LimbWords>
inline Limb<LimbWords> add_u64_limb(const Limb<LimbWords>& a, uint64_t v) noexcept {
    Limb<LimbWords> out{};
    uint64_t carry = v;
    for (size_t i = 0; i < LimbWords; ++i) {
        const unsigned __int128 s = static_cast<unsigned __int128>(a[i]) + carry;
        out[i] = static_cast<uint64_t>(s);
        carry = static_cast<uint64_t>(s >> 64);
    }
    return out;
}

template <size_t LimbWords, typename Elem>
inline Limb<LimbWords> load_limb(const Elem& f) noexcept {
    Limb<LimbWords> out{};
    for (size_t i = 0; i < LimbWords; ++i) {
        out[i] = f.w[i];
    }
    return out;
}

template <size_t LimbWords, typename Elem>
inline void store_limb(Elem& f, const Limb<LimbWords>& v) noexcept {
    for (size_t i = 0; i < LimbWords; ++i) {
        f.w[i] = v[i];
    }
    for (size_t i = LimbWords; i < sizeof(f.w) / sizeof(f.w[0]); ++i) {
        f.w[i] = 0ULL;
    }
}

} // namespace

template <typename Field>
typename ProthNttBackend<Field>::SubNttPlan ProthNttBackend<Field>::build_plan(size_t len) {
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
        const Elem w_fwd = Field::root_of_unity(static_cast<uint64_t>(len));
        const Elem w_inv = Field::inv(w_fwd);
        const Elem w_fwd_mont = Field::to_mont(w_fwd);
        const Elem w_inv_mont = Field::to_mont(w_inv);

        Elem cur_fwd = Field::R_MOD_Q;
        Elem cur_inv = Field::R_MOD_Q;
        for (size_t i = 0; i < half; ++i) {
            plan.roots_fwd_mont[i] = cur_fwd;
            plan.roots_inv_mont[i] = cur_inv;
            cur_fwd = Field::mont_mul(cur_fwd, w_fwd_mont);
            cur_inv = Field::mont_mul(cur_inv, w_inv_mont);
        }
    }

    return plan;
}

template <typename Field>
ProthNttBackend<Field>::ProthNttBackend(
    const preflight::NttParams& params,
    size_t num_threads)
    : params_(params),
      pool_(num_threads),
      buf_(params.N, Field::ZERO),
      tmp_(params.R > 1 ? params.N : 0ULL, Field::ZERO),
      plan_r_(params.R > 1 ? build_plan(static_cast<size_t>(params.R)) : SubNttPlan{}),
      plan_c_(build_plan(static_cast<size_t>(params.C))) {
    const size_t R = static_cast<size_t>(params_.R);
    Elem n_field{};
    n_field.w[0] = params_.N;
    const Elem n_inv = Field::inv(n_field);
    // Pre-scale by R^2 mod q so mont_mul(x * R^{-1}, n_inv_r2_mont_) = x * N^{-1} mod q
    n_inv_r2_mont_ = Field::to_mont(Field::to_mont(n_inv));

    if (R > 1) {
        const Elem w_n = Field::root_of_unity(params_.N);
        const Elem w_n_inv = Field::inv(w_n);
        const Elem w_n_mont = Field::to_mont(w_n);
        const Elem w_n_inv_mont = Field::to_mont(w_n_inv);

        row_step_fwd_mont_.resize(R);
        row_step_inv_mont_.resize(R);
        Elem cur_fwd = Field::R_MOD_Q;
        Elem cur_inv = Field::R_MOD_Q;
        for (size_t r = 0; r < R; ++r) {
            row_step_fwd_mont_[r] = cur_fwd;
            row_step_inv_mont_[r] = cur_inv;
            cur_fwd = Field::mont_mul(cur_fwd, w_n_mont);
            cur_inv = Field::mont_mul(cur_inv, w_n_inv_mont);
        }
    }

    set_initial_four();
}

template <typename Field>
void ProthNttBackend<Field>::set_initial_four() {
    std::fill(buf_.begin(), buf_.end(), Field::ZERO);
    if (params_.L > 0) {
        buf_[0].w[0] = 4ULL;
    }
}

template <typename Field>
void ProthNttBackend<Field>::set_limbs(const std::vector<uint64_t>& limbs) {
    constexpr size_t LimbWords = (Field::MAX_LIMB_BITS + 63U) / 64U;
    const size_t num_u64 = static_cast<size_t>((params_.p + 63ULL) / 64ULL);
    if (limbs.size() != num_u64) {
        throw std::invalid_argument("set_limbs: limb count mismatch");
    }

    std::fill(buf_.begin(), buf_.end(), Field::ZERO);
    const uint32_t b = params_.limb_bits;
    const size_t L = static_cast<size_t>(params_.L);
    const Limb<LimbWords> mask_b = mask_bits<LimbWords>(b);

    // Unpack canonical 64-bit words into L base-2^b limbs
    size_t bit_pos = 0;
    for (size_t j = 0; j < L; ++j) {
        Limb<LimbWords> v{};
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
            if (dst_off + take > 64U && dst_word + 1 < LimbWords) {
                v[dst_word + 1] |= (chunk >> (64U - dst_off));
            }
            k += take;
        }
        store_limb<LimbWords>(buf_[j], and_limb<LimbWords>(v, mask_b));
        bit_pos += b;
    }
}

template <typename Field>
std::vector<uint64_t> ProthNttBackend<Field>::get_limbs() const {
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

template <typename Field>
void ProthNttBackend<Field>::run_1d_ntt(
    Elem* data,
    const SubNttPlan& plan,
    bool inverse,
    const Elem* scale_mont) const {
    const size_t len = plan.len;

    // Bit-reversal permutation
    for (size_t i = 0; i < len; ++i) {
        const size_t j = plan.bitrev[i];
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    const Elem* roots = inverse ? plan.roots_inv_mont.data() : plan.roots_fwd_mont.data();
    for (size_t half = 1; half < len; half <<= 1) {
        const size_t step_len = half << 1;
        const size_t stride = len / step_len;
        for (size_t i = 0; i < len; i += step_len) {
            for (size_t j = 0; j < half; ++j) {
                const Elem& w = roots[j * stride];
                const Elem u = data[i + j];
                const Elem v = Field::mont_mul(data[i + j + half], w);
                data[i + j] = Field::add(u, v);
                data[i + j + half] = Field::sub(u, v);
            }
        }
    }

    if (scale_mont != nullptr) {
        for (size_t i = 0; i < len; ++i) {
            data[i] = Field::mont_mul(data[i], *scale_mont);
        }
    }
}

template <typename Field>
void ProthNttBackend<Field>::carry_fold_sub2() {
    constexpr size_t LimbWords = (Field::MAX_LIMB_BITS + 63U) / 64U;
    static_assert(LimbWords <= Field::WORDS, "LimbWords must not exceed Field::WORDS");

    const size_t L = static_cast<size_t>(params_.L);
    const uint32_t b = params_.limb_bits;
    const Limb<LimbWords> mask_b = mask_bits<LimbWords>(b);
    const size_t conv_len = std::min(buf_.size(), 2 * L);

    // 1. Base-2^b carry propagation across conv_len coefficients
    uint64_t carry[Field::WORDS] = {};
    for (size_t i = 0; i < conv_len; ++i) {
        uint64_t sum[Field::WORDS];
        uint64_t c = 0;
        for (size_t w = 0; w < Field::WORDS; ++w) {
            const unsigned __int128 s =
                static_cast<unsigned __int128>(buf_[i].w[w]) + carry[w] + c;
            sum[w] = static_cast<uint64_t>(s);
            c = static_cast<uint64_t>(s >> 64);
        }
        Limb<LimbWords> low_b{};
        for (size_t w = 0; w < LimbWords; ++w) {
            low_b[w] = sum[w] & mask_b[w];
        }
        store_limb<LimbWords>(buf_[i], low_b);
        shr_words<Field::WORDS>(sum, b, carry);
    }

    // 2. Fold mod (2^p - 1) in-place
    const uint32_t r = static_cast<uint32_t>(params_.p - static_cast<uint64_t>(L - 1) * b);
    const Limb<LimbWords> mask_r = mask_bits<LimbWords>(r);

    uint64_t add_carry = 0;
    for (size_t j = 0; j < L; ++j) {
        const Limb<LimbWords> bj = load_limb<LimbWords>(buf_[j]);
        const Limb<LimbWords> low_j = (j + 1 < L) ? bj : and_limb<LimbWords>(bj, mask_r);

        const Limb<LimbWords> lo_src = load_limb<LimbWords>(buf_[L - 1 + j]);
        const Limb<LimbWords> lo_part = shr_limb<LimbWords>(lo_src, r);
        const Limb<LimbWords> hi_src = (L + j < conv_len)
            ? load_limb<LimbWords>(buf_[L + j])
            : Limb<LimbWords>{};
        const Limb<LimbWords> hi_part = shl_limb<LimbWords>(and_limb<LimbWords>(hi_src, mask_r), b - r);
        const Limb<LimbWords> high_j = and_limb<LimbWords>(or_limb<LimbWords>(lo_part, hi_part), mask_b);

        const Limb<LimbWords> sum = add_u64_limb<LimbWords>(add_limb<LimbWords>(low_j, high_j), add_carry);
        store_limb<LimbWords>(buf_[j], and_limb<LimbWords>(sum, mask_b));
        const Limb<LimbWords> next_c = shr_limb<LimbWords>(sum, b);
        add_carry = next_c[0];
    }

    if (conv_len > L) {
        std::fill(
            buf_.begin() + static_cast<std::ptrdiff_t>(L),
            buf_.begin() + static_cast<std::ptrdiff_t>(conv_len),
            Field::ZERO);
    }

    // Wrap any overflow above bit p back into bit 0
    {
        const Limb<LimbWords> top_over = shr_limb<LimbWords>(load_limb<LimbWords>(buf_[L - 1]), r);
        Limb<LimbWords> carry_limb{};
        carry_limb[0] = add_carry;
        Limb<LimbWords> extra = add_limb<LimbWords>(top_over, shl_limb<LimbWords>(carry_limb, b - r));
        store_limb<LimbWords>(buf_[L - 1], and_limb<LimbWords>(load_limb<LimbWords>(buf_[L - 1]), mask_r));

        for (size_t j = 0; j < L && !is_zero_limb<LimbWords>(extra); ++j) {
            const Limb<LimbWords> sum = add_limb<LimbWords>(load_limb<LimbWords>(buf_[j]), extra);
            store_limb<LimbWords>(buf_[j], and_limb<LimbWords>(sum, mask_b));
            extra = shr_limb<LimbWords>(sum, b);
        }

        const Limb<LimbWords> top_over2 = shr_limb<LimbWords>(load_limb<LimbWords>(buf_[L - 1]), r);
        if (!is_zero_limb<LimbWords>(extra) || !is_zero_limb<LimbWords>(top_over2)) {
            Limb<LimbWords> wrap = add_limb<LimbWords>(top_over2, shl_limb<LimbWords>(extra, b - r));
            store_limb<LimbWords>(buf_[L - 1], and_limb<LimbWords>(load_limb<LimbWords>(buf_[L - 1]), mask_r));
            for (size_t j = 0; j < L && !is_zero_limb<LimbWords>(wrap); ++j) {
                const Limb<LimbWords> sum = add_limb<LimbWords>(load_limb<LimbWords>(buf_[j]), wrap);
                store_limb<LimbWords>(buf_[j], and_limb<LimbWords>(sum, mask_b));
                wrap = shr_limb<LimbWords>(sum, b);
            }
        }
    }

    // 3. Canonicalize 2^p - 1 -> 0 before subtracting 2
    bool all_ones = eq_limb<LimbWords>(load_limb<LimbWords>(buf_[L - 1]), mask_r);
    if (all_ones) {
        for (size_t j = 0; j + 1 < L; ++j) {
            if (!eq_limb<LimbWords>(load_limb<LimbWords>(buf_[j]), mask_b)) {
                all_ones = false;
                break;
            }
        }
        if (all_ones) {
            std::fill(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(L), Field::ZERO);
        }
    }

    // 4. Subtract 2 mod (2^p - 1)
    bool upper_zero = true;
    for (size_t j = 1; j < L; ++j) {
        if (!is_zero_limb<LimbWords>(load_limb<LimbWords>(buf_[j]))) {
            upper_zero = false;
            break;
        }
    }

    uint64_t limb0_hi = 0ULL;
    for (size_t w = 1; w < LimbWords; ++w) {
        limb0_hi |= buf_[0].w[w];
    }

    if (upper_zero && limb0_hi == 0ULL && buf_[0].w[0] < 2ULL) {
        const uint64_t v = buf_[0].w[0];
        const uint64_t sub_amt = 2ULL - v;
        if (L == 1) {
            Limb<LimbWords> res = mask_r;
            res[0] -= sub_amt;
            store_limb<LimbWords>(buf_[0], res);
        } else {
            Limb<LimbWords> res = mask_b;
            res[0] -= sub_amt;
            store_limb<LimbWords>(buf_[0], res);
            for (size_t j = 1; j + 1 < L; ++j) {
                store_limb<LimbWords>(buf_[j], mask_b);
            }
            store_limb<LimbWords>(buf_[L - 1], mask_r);
        }
    } else {
        uint64_t borrow = 2ULL;
        for (size_t j = 0; j < L && borrow > 0; ++j) {
            Limb<LimbWords> cur = load_limb<LimbWords>(buf_[j]);
            uint64_t cur_hi = 0ULL;
            for (size_t w = 1; w < LimbWords; ++w) {
                cur_hi |= cur[w];
            }
            if (cur_hi != 0ULL || cur[0] >= borrow) {
                uint64_t bw = borrow;
                for (size_t w = 0; w < LimbWords && bw > 0; ++w) {
                    const uint64_t prev = cur[w];
                    cur[w] = prev - bw;
                    bw = (prev < bw) ? 1ULL : 0ULL;
                }
                store_limb<LimbWords>(buf_[j], cur);
                borrow = 0;
            } else {
                const uint64_t diff = borrow - cur[0];
                Limb<LimbWords> res = mask_b;
                res[0] -= (diff - 1ULL);
                store_limb<LimbWords>(buf_[j], res);
                borrow = 1ULL;
            }
        }
    }
}

template <typename Field>
void ProthNttBackend<Field>::run_1d_ntt_parallel(
    Elem* data,
    const SubNttPlan& plan,
    bool inverse,
    const Elem* scale_mont) {
    const size_t len = plan.len;
    if (pool_.num_threads() == 1 || len <= 1) {
        run_1d_ntt(data, plan, inverse, scale_mont);
        return;
    }

    pool_.parallel_for(len, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const size_t j = plan.bitrev[i];
            if (i < j) {
                std::swap(data[i], data[j]);
            }
        }
    });

    const Elem* roots = inverse ? plan.roots_inv_mont.data() : plan.roots_fwd_mont.data();
    const size_t nthreads = pool_.num_threads();
    for (size_t half = 1; half < len; half <<= 1) {
        const size_t step_len = half << 1;
        const size_t num_blocks = len / step_len;
        const size_t stride = len / step_len;

        if (num_blocks >= nthreads) {
            pool_.parallel_for(num_blocks, [&](size_t b_begin, size_t b_end) {
                for (size_t b = b_begin; b < b_end; ++b) {
                    Elem* block = data + b * step_len;
                    for (size_t j = 0; j < half; ++j) {
                        const Elem& w = roots[j * stride];
                        const Elem u = block[j];
                        const Elem v = Field::mont_mul(block[j + half], w);
                        block[j] = Field::add(u, v);
                        block[j + half] = Field::sub(u, v);
                    }
                }
            });
        } else {
            pool_.parallel_for(half, [&](size_t j_begin, size_t j_end) {
                for (size_t i = 0; i < len; i += step_len) {
                    Elem* block = data + i;
                    for (size_t j = j_begin; j < j_end; ++j) {
                        const Elem& w = roots[j * stride];
                        const Elem u = block[j];
                        const Elem v = Field::mont_mul(block[j + half], w);
                        block[j] = Field::add(u, v);
                        block[j + half] = Field::sub(u, v);
                    }
                }
            });
        }
    }

    if (scale_mont != nullptr) {
        pool_.parallel_for(len, [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                data[i] = Field::mont_mul(data[i], *scale_mont);
            }
        });
    }
}

template <typename Field>
void ProthNttBackend<Field>::step_1d() {
    const size_t N = static_cast<size_t>(params_.N);
    run_1d_ntt_parallel(buf_.data(), plan_c_, false, nullptr);
    pool_.parallel_for(N, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            buf_[i] = Field::mont_mul(buf_[i], buf_[i]);
        }
    });
    run_1d_ntt_parallel(buf_.data(), plan_c_, true, &n_inv_r2_mont_);
    carry_fold_sub2();
}

template <typename Field>
void ProthNttBackend<Field>::step() {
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
            run_1d_ntt(tmp_.data() + c * R, plan_r_, false, nullptr);
        }
    });

    // 3. Transpose C x R -> R x C
    transpose_blocked(tmp_.data(), buf_.data(), C, R, pool_);

    // 4. Twiddle multiply + Row forward NTT + Pointwise squaring + Row inverse NTT + Inverse twiddle
    pool_.parallel_for(R, [&](size_t r_begin, size_t r_end) {
        for (size_t r = r_begin; r < r_end; ++r) {
            Elem* row = buf_.data() + r * C;

            // Twiddle multiply by w_N^(r*c)
            const Elem& step_fwd = row_step_fwd_mont_[r];
            Elem w = Field::R_MOD_Q;
            for (size_t c = 0; c < C; ++c) {
                row[c] = Field::mont_mul(row[c], w);
                w = Field::mont_mul(w, step_fwd);
            }

            // Forward NTT of length C
            run_1d_ntt(row, plan_c_, false, nullptr);

            // Pointwise squaring: mont_mul(x, x) = x^2 * R^{-1} mod q
            for (size_t c = 0; c < C; ++c) {
                row[c] = Field::mont_mul(row[c], row[c]);
            }

            // Inverse NTT of length C
            run_1d_ntt(row, plan_c_, true, nullptr);

            // Inverse twiddle multiply by w_N^(-r*c)
            const Elem& step_inv = row_step_inv_mont_[r];
            Elem wi = Field::R_MOD_Q;
            for (size_t c = 0; c < C; ++c) {
                row[c] = Field::mont_mul(row[c], wi);
                wi = Field::mont_mul(wi, step_inv);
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

template <typename Field>
bool ProthNttBackend<Field>::is_zero() const {
    constexpr size_t LimbWords = (Field::MAX_LIMB_BITS + 63U) / 64U;
    const size_t L = static_cast<size_t>(params_.L);
    bool all_zero = true;
    for (size_t j = 0; j < L; ++j) {
        if (!is_zero_limb<LimbWords>(load_limb<LimbWords>(buf_[j]))) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        return true;
    }

    const uint32_t b = params_.limb_bits;
    const Limb<LimbWords> mask_b = mask_bits<LimbWords>(b);
    const uint32_t r = static_cast<uint32_t>(params_.p - static_cast<uint64_t>(L - 1) * b);
    const Limb<LimbWords> mask_r = mask_bits<LimbWords>(r);

    if (!eq_limb<LimbWords>(load_limb<LimbWords>(buf_[L - 1]), mask_r)) {
        return false;
    }
    for (size_t j = 0; j + 1 < L; ++j) {
        if (!eq_limb<LimbWords>(load_limb<LimbWords>(buf_[j]), mask_b)) {
            return false;
        }
    }
    return true;
}

template <typename Field>
uint64_t ProthNttBackend<Field>::residue_hash64() const {
    const auto limbs = get_limbs();
    return hash::fnv1a_64(std::span<const uint64_t>(limbs.data(), limbs.size()));
}

template <typename Field>
std::array<uint8_t, 32> ProthNttBackend<Field>::residue_hash256() const {
    const auto limbs = get_limbs();
    return hash::sha256_limbs(std::span<const uint64_t>(limbs.data(), limbs.size()));
}

template class ProthNttBackend<Proth448>;
template class ProthNttBackend<Proth832>;

} // namespace llv::engine
