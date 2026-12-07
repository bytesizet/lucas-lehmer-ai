#include "engine/gmp_backend.hpp"
#include "engine/hash.hpp"

#include <algorithm>
#include <stdexcept>

namespace llv::engine {

namespace {
constexpr uint32_t kNumbBits = static_cast<uint32_t>(GMP_NUMB_BITS);
constexpr mp_limb_t kNumbMask = GMP_NUMB_MASK;
} // namespace

GmpBackend::GmpBackend(const preflight::NttParams& params,
                       size_t karatsuba_levels,
                       size_t karatsuba_threshold)
    : params_(params)
    , karatsuba_levels_(karatsuba_levels)
    , karatsuba_threshold_(karatsuba_threshold) {
    static_assert(GMP_NAIL_BITS == 0, "GmpBackend requires GMP_NAIL_BITS == 0");
    if (params_.p < 3) {
        throw std::invalid_argument("GmpBackend: exponent p must be >= 3");
    }

    limb_words_ = static_cast<size_t>((params_.p + kNumbBits - 1ULL) / kNumbBits);
    top_bits_ = static_cast<uint32_t>(params_.p % kNumbBits);
    top_mask_ = (top_bits_ == 0U)
        ? kNumbMask
        : ((mp_limb_t(1) << top_bits_) - mp_limb_t(1));

    s_.assign(limb_words_, mp_limb_t(0));
    prod_.assign(2 * limb_words_, mp_limb_t(0));
    hi_.assign(limb_words_ + 1, mp_limb_t(0));

    const size_t min_threshold = std::max<size_t>(2, karatsuba_threshold_);
    if (karatsuba_levels_ >= 1 && limb_words_ >= min_threshold) {
        karatsuba_mid_ = limb_words_ / 2;
        const size_t hi_len = limb_words_ - karatsuba_mid_;
        sum_buf_.assign(hi_len + 1, mp_limb_t(0));
        p1_.assign(2 * (hi_len + 1), mp_limb_t(0));
        pool_ = std::make_unique<ThreadPool>(3);
    }

    set_initial_four();
}

void GmpBackend::set_initial_four() {
    std::fill(s_.begin(), s_.end(), mp_limb_t(0));
    s_[0] = mp_limb_t(4);
}

void GmpBackend::set_limbs(const std::vector<uint64_t>& limbs) {
    if (limbs.size() != params_.L) {
        throw std::invalid_argument("set_limbs: limb count mismatch");
    }
    if (params_.limb_bits == 0 || params_.limb_bits > 64) {
        throw std::invalid_argument("set_limbs: unsupported limb_bits");
    }

    std::fill(s_.begin(), s_.end(), mp_limb_t(0));

    const uint32_t b = params_.limb_bits;
    uint64_t bit_pos = 0;
    for (size_t i = 0; i < limbs.size(); ++i) {
        const uint64_t v = limbs[i];
        if (v != 0ULL) {
            const size_t w_idx = static_cast<size_t>(bit_pos / kNumbBits);
            const uint32_t w_off = static_cast<uint32_t>(bit_pos % kNumbBits);
            if (w_idx < limb_words_) {
                s_[w_idx] |= static_cast<mp_limb_t>(v << w_off) & kNumbMask;
            }
            if (w_off + b > kNumbBits && w_idx + 1 < limb_words_) {
                s_[w_idx + 1] |= static_cast<mp_limb_t>(v >> (kNumbBits - w_off)) & kNumbMask;
            }
        }
        bit_pos += b;
    }
    s_[limb_words_ - 1] &= top_mask_;
}

std::vector<uint64_t> GmpBackend::get_limbs() const {
    if (params_.limb_bits == 0 || params_.limb_bits > 64) {
        throw std::invalid_argument("get_limbs: unsupported limb_bits");
    }

    std::vector<uint64_t> limbs(static_cast<size_t>(params_.L), 0ULL);
    const uint32_t b = params_.limb_bits;
    const uint64_t mask_b = (b == 64) ? ~0ULL : ((1ULL << b) - 1ULL);

    uint64_t bit_pos = 0;
    for (size_t i = 0; i < limbs.size(); ++i) {
        const size_t w_idx = static_cast<size_t>(bit_pos / kNumbBits);
        const uint32_t w_off = static_cast<uint32_t>(bit_pos % kNumbBits);
        uint64_t v = 0ULL;
        if (w_idx < limb_words_) {
            v = static_cast<uint64_t>(s_[w_idx]) >> w_off;
            if (w_off + b > kNumbBits && w_idx + 1 < limb_words_) {
                v |= static_cast<uint64_t>(s_[w_idx + 1]) << (kNumbBits - w_off);
            }
        }
        limbs[i] = v & mask_b;
        bit_pos += b;
    }
    return limbs;
}

void GmpBackend::step() {
    const mp_size_t W = static_cast<mp_size_t>(limb_words_);

    // 1. prod_ = s_^2
    if (pool_) {
        const mp_size_t m = static_cast<mp_size_t>(karatsuba_mid_);
        const mp_size_t hi_len = W - m;
        pool_->parallel_for(3, [&](size_t begin, size_t end) {
            for (size_t t = begin; t < end; ++t) {
                if (t == 0) {
                    mpn_sqr(prod_.data(), s_.data(), m);
                } else if (t == 1) {
                    mpn_sqr(prod_.data() + 2 * m, s_.data() + m, hi_len);
                } else {
                    const mp_limb_t carry =
                        mpn_add(sum_buf_.data(), s_.data() + m, hi_len, s_.data(), m);
                    sum_buf_[static_cast<size_t>(hi_len)] = carry;
                    mpn_sqr(p1_.data(), sum_buf_.data(), hi_len + 1);
                }
            }
        });

        const mp_size_t p1_len = 2 * (hi_len + 1);
        mpn_sub(p1_.data(), p1_.data(), p1_len, prod_.data(), 2 * m);
        mpn_sub(p1_.data(), p1_.data(), p1_len, prod_.data() + 2 * m, 2 * hi_len);

        const mp_size_t prod_hi_len = 2 * W - m;
        const mp_size_t add_len = std::min(prod_hi_len, p1_len);
        mpn_add(prod_.data() + m, prod_.data() + m, prod_hi_len, p1_.data(), add_len);
    } else {
        mpn_sqr(prod_.data(), s_.data(), W);
    }

    // 2. prod_ -= 2 (wrap mod 2^p - 1 if s_^2 < 2)
    if (mpn_sub_1(prod_.data(), prod_.data(), 2 * W, mp_limb_t(2)) != 0) {
        const mp_limb_t s2 = prod_[0] + mp_limb_t(2); // 0 or 1
        std::fill(prod_.begin(), prod_.end(), mp_limb_t(0));
        for (size_t i = 0; i + 1 < limb_words_; ++i) {
            prod_[i] = kNumbMask;
        }
        prod_[limb_words_ - 1] = top_mask_;
        mpn_sub_1(prod_.data(), prod_.data(), W, mp_limb_t(2) - s2);
    }

    // 3. Fold mod (2^p - 1): s_ = lo + hi
    if (top_bits_ == 0U) {
        std::copy_n(prod_.data() + limb_words_, limb_words_, hi_.data());
    } else {
        mpn_rshift(hi_.data(), prod_.data() + limb_words_ - 1, W + 1, top_bits_);
        prod_[limb_words_ - 1] &= top_mask_;
    }

    const mp_limb_t carry = mpn_add_n(s_.data(), prod_.data(), hi_.data(), W);
    const mp_limb_t overflow = (top_bits_ == 0U)
        ? carry
        : ((s_[limb_words_ - 1] >> top_bits_) | (carry << (kNumbBits - top_bits_)));
    s_[limb_words_ - 1] &= top_mask_;

    if (overflow != 0) {
        const mp_limb_t c2 = mpn_add_1(s_.data(), s_.data(), W, overflow);
        const mp_limb_t ov2 = (top_bits_ == 0U)
            ? c2
            : ((s_[limb_words_ - 1] >> top_bits_) | (c2 << (kNumbBits - top_bits_)));
        s_[limb_words_ - 1] &= top_mask_;
        if (ov2 != 0) {
            mpn_add_1(s_.data(), s_.data(), W, ov2);
        }
    }

    // 4. Canonicalize 2^p - 1 -> 0
    if (s_[limb_words_ - 1] == top_mask_) {
        bool all_ones = true;
        for (size_t i = 0; i + 1 < limb_words_; ++i) {
            if (s_[i] != kNumbMask) {
                all_ones = false;
                break;
            }
        }
        if (all_ones) {
            std::fill(s_.begin(), s_.end(), mp_limb_t(0));
        }
    }
}

bool GmpBackend::is_zero() const {
    bool all_zero = true;
    for (mp_limb_t w : s_) {
        if (w != mp_limb_t(0)) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        return true;
    }

    if (s_[limb_words_ - 1] != top_mask_) {
        return false;
    }
    for (size_t i = 0; i + 1 < limb_words_; ++i) {
        if (s_[i] != kNumbMask) {
            return false;
        }
    }
    return true;
}

uint64_t GmpBackend::residue_hash64() const {
    const auto limbs = get_limbs();
    return hash::fnv1a_64(limbs);
}

std::array<uint8_t, 32> GmpBackend::residue_hash256() const {
    const auto limbs = get_limbs();
    return hash::sha256_limbs(limbs);
}

} // namespace llv::engine
