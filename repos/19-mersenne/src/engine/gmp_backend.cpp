#include "engine/gmp_backend.hpp"
#include "engine/hash.hpp"

#include <algorithm>
#include <stdexcept>
#include <thread>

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
    const size_t max_depth = std::min<size_t>(karatsuba_levels_, 3);
    size_t block_len = limb_words_;
    while (effective_depth_ < max_depth && block_len >= min_threshold) {
        ++effective_depth_;
        block_len /= 2;
    }

    if (effective_depth_ >= 1) {
        size_t num_leaves = 1;
        for (size_t i = 0; i < effective_depth_; ++i) {
            num_leaves *= 3;
        }
        const size_t num_nodes = (num_leaves - 1) / 2;
        nodes_.resize(num_nodes);
        leaves_.reserve(num_leaves);

        nodes_[0].in_ptr = s_.data();
        nodes_[0].out_ptr = prod_.data();
        nodes_[0].in_len = static_cast<mp_size_t>(limb_words_);

        for (size_t idx = 0; idx < num_nodes; ++idx) {
            auto& node = nodes_[idx];
            node.m = node.in_len / 2;
            node.h = node.in_len - node.m;
            node.sum_buf.assign(static_cast<size_t>(node.h + 1), mp_limb_t(0));
            node.p1.assign(static_cast<size_t>(2 * (node.h + 1)), mp_limb_t(0));

            const mp_limb_t* child_in[3] = {
                node.in_ptr,
                node.in_ptr + node.m,
                node.sum_buf.data()
            };
            const mp_size_t child_len[3] = {
                node.m,
                node.h,
                node.h + 1
            };
            mp_limb_t* child_out[3] = {
                node.out_ptr,
                node.out_ptr + 2 * node.m,
                node.p1.data()
            };

            const size_t first_child = 3 * idx + 1;
            if (first_child < num_nodes) {
                for (size_t c = 0; c < 3; ++c) {
                    auto& child = nodes_[first_child + c];
                    child.in_ptr = child_in[c];
                    child.in_len = child_len[c];
                    child.out_ptr = child_out[c];
                }
            } else {
                for (size_t c = 0; c < 3; ++c) {
                    leaves_.push_back(KaratsubaLeaf{child_in[c], child_out[c], child_len[c]});
                }
            }
        }

        const size_t hw = std::max<size_t>(1, std::thread::hardware_concurrency());
        pool_ = std::make_unique<ThreadPool>(std::min(num_leaves, hw));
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
        // Phase 1: Top-down sum preparation (A + C)
        for (auto& node : nodes_) {
            const mp_limb_t carry = mpn_add(
                node.sum_buf.data(),
                node.in_ptr + node.m, node.h,
                node.in_ptr, node.m);
            node.sum_buf[static_cast<size_t>(node.h)] = carry;
        }

        // Phase 2: Parallel leaf squaring
        pool_->parallel_for(leaves_.size(), [&](size_t begin, size_t end) {
            for (size_t t = begin; t < end; ++t) {
                const auto& leaf = leaves_[t];
                mpn_sqr(leaf.out_ptr, leaf.in_ptr, leaf.in_len);
            }
        });

        // Phase 3: Bottom-up Karatsuba recombination
        for (size_t i = nodes_.size(); i-- > 0;) {
            auto& node = nodes_[i];
            const mp_size_t p1_len = 2 * (node.h + 1);
            mpn_sub(node.p1.data(), node.p1.data(), p1_len, node.out_ptr, 2 * node.m);
            mpn_sub(node.p1.data(), node.p1.data(), p1_len, node.out_ptr + 2 * node.m, 2 * node.h);

            const mp_size_t out_hi_len = 2 * node.in_len - node.m;
            const mp_size_t add_len = std::min(out_hi_len, p1_len);
            mpn_add(node.out_ptr + node.m, node.out_ptr + node.m, out_hi_len, node.p1.data(), add_len);
        }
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
