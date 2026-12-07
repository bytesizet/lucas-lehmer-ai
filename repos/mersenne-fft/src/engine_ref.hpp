#pragma once

#include "engine.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace llv {

/// Exact uint64_t limb Lucas-Lehmer engine for small exponents (p <= 100000).
class ReferenceEngine final : public SquaringEngine {
public:
    explicit ReferenceEngine(uint64_t p)
        : p_(p),
          words_(static_cast<size_t>((p + 63) / 64)),
          top_bits_(static_cast<unsigned>(p % 64)),
          top_mask_(top_bits_ == 0 ? ~uint64_t{0} : ((uint64_t{1} << top_bits_) - 1)),
          limbs_(words_, 0),
          prod_(words_ * 2 + 1, 0) {
        if (p <= 2 || p > 100000) {
            throw std::invalid_argument("ReferenceEngine requires 2 < p <= 100000");
        }
        init_four();
    }

    void init_four() override {
        std::fill(limbs_.begin(), limbs_.end(), 0);
        limbs_[0] = 4;
        reduce_mersenne();
    }

    void square_sub_2() override {
        std::fill(prod_.begin(), prod_.end(), 0);

        // Exact schoolbook squaring: limbs_ * limbs_ -> prod_
        for (size_t i = 0; i < words_; ++i) {
            uint64_t ai = limbs_[i];
            if (ai == 0) continue;
            uint64_t carry = 0;
            for (size_t j = 0; j < words_; ++j) {
                uint64_t lo = 0, hi = 0;
                mul_u64(ai, limbs_[j], lo, hi);
                uint64_t c1 = 0, c2 = 0;
                uint64_t s1 = add_u64(prod_[i + j], lo, c1);
                uint64_t s2 = add_u64(s1, carry, c2);
                prod_[i + j] = s2;
                carry = hi + c1 + c2;
            }
            prod_[i + words_] += carry;
        }

        // Split prod_ at bit p_: lo = prod_[0..p-1], hi = prod_ >> p_
        for (size_t i = 0; i < words_; ++i) {
            limbs_[i] = prod_[i];
        }
        limbs_[words_ - 1] &= top_mask_;

        // Add hi = (prod_ >> p_) to limbs_
        uint64_t carry = 0;
        for (size_t i = 0; i < words_; ++i) {
            uint64_t hi_word = 0;
            if (top_bits_ == 0) {
                hi_word = (words_ + i < prod_.size()) ? prod_[words_ + i] : 0;
            } else {
                size_t src = (words_ - 1) + i;
                uint64_t w0 = (src < prod_.size()) ? prod_[src] : 0;
                uint64_t w1 = (src + 1 < prod_.size()) ? prod_[src + 1] : 0;
                hi_word = (w0 >> top_bits_) | (w1 << (64 - top_bits_));
            }
            uint64_t c1 = 0, c2 = 0;
            uint64_t s1 = add_u64(limbs_[i], hi_word, c1);
            uint64_t s2 = add_u64(s1, carry, c2);
            limbs_[i] = s2;
            carry = c1 + c2;
        }

        // Extra word from hi if any (prod_ has at most 2p bits, so hi has <= p bits,
        // meaning carry from adding hi_word into top word might spill above bit p).
        reduce_mersenne_with_carry(carry);

        // Subtract 2 modulo (2^p - 1)
        sub_two();
    }

    bool is_zero() const override {
        for (uint64_t w : limbs_) {
            if (w != 0) return false;
        }
        return true;
    }

    double max_roundoff() const override { return 0.0; }
    void reset_max_roundoff() override {}

    uint64_t residue_64() const override {
        return limbs_[0];
    }

    uint64_t fft_len() const override { return 0; }

    std::span<const std::byte> raw_state() const override {
        return std::as_bytes(std::span<const uint64_t>(limbs_));
    }

    void load_state(std::span<const std::byte> bytes) override {
        if (bytes.size() != limbs_.size() * sizeof(uint64_t)) {
            throw std::runtime_error("ReferenceEngine: invalid state size");
        }
        std::memcpy(limbs_.data(), bytes.data(), bytes.size());
    }

private:
    static inline uint64_t add_u64(uint64_t a, uint64_t b, uint64_t& carry_out) {
        uint64_t s = a + b;
        carry_out = (s < a) ? 1 : 0;
        return s;
    }

    static inline void mul_u64(uint64_t a, uint64_t b, uint64_t& lo, uint64_t& hi) {
#if defined(__SIZEOF_INT128__)
        unsigned __int128 p = static_cast<unsigned __int128>(a) * b;
        lo = static_cast<uint64_t>(p);
        hi = static_cast<uint64_t>(p >> 64);
#else
        uint64_t a0 = a & 0xFFFFFFFFULL, a1 = a >> 32;
        uint64_t b0 = b & 0xFFFFFFFFULL, b1 = b >> 32;
        uint64_t p00 = a0 * b0;
        uint64_t p01 = a0 * b1;
        uint64_t p10 = a1 * b0;
        uint64_t p11 = a1 * b1;
        uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFULL) + (p10 & 0xFFFFFFFFULL);
        lo = (p00 & 0xFFFFFFFFULL) | (mid << 32);
        hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
#endif
    }

    void reduce_mersenne() {
        reduce_mersenne_with_carry(0);
    }

    void reduce_mersenne_with_carry(uint64_t extra_carry) {
        // Fold bits >= p back into bit 0
        while (true) {
            uint64_t overflow = 0;
            if (top_bits_ == 0) {
                overflow = extra_carry;
            } else {
                overflow = (limbs_[words_ - 1] >> top_bits_) | (extra_carry << (64 - top_bits_));
                limbs_[words_ - 1] &= top_mask_;
            }
            extra_carry = 0;
            if (overflow == 0) break;

            uint64_t c = overflow;
            for (size_t i = 0; i < words_ && c != 0; ++i) {
                uint64_t c_out = 0;
                limbs_[i] = add_u64(limbs_[i], c, c_out);
                c = c_out;
            }
            extra_carry = c;
        }

        // If limbs_ == 2^p - 1, normalize to 0
        bool all_ones = (limbs_[words_ - 1] == top_mask_);
        for (size_t i = 0; all_ones && i + 1 < words_; ++i) {
            if (limbs_[i] != ~uint64_t{0}) all_ones = false;
        }
        if (all_ones) {
            std::fill(limbs_.begin(), limbs_.end(), 0);
        }
    }

    void sub_two() {
        uint64_t borrow = 2;
        for (size_t i = 0; i < words_ && borrow != 0; ++i) {
            uint64_t prev = limbs_[i];
            limbs_[i] = prev - borrow;
            borrow = (prev < borrow) ? 1 : 0;
        }
        if (borrow != 0) {
            // Borrowed 2^p; since 2^p == 1 (mod 2^p - 1), add (2^p - 1) back:
            // limbs_ currently holds (val - 2 + 2^p_words), wait:
            // Specifically, if p is not a multiple of 64, borrowing out of words_-1
            // borrowed 2^(64*words_). We want + (2^p - 1) - 2^(64*words_)?
            // Simpler: mask limbs_[words_-1] &= top_mask_ (that's adding 2^p - 2^(64*words_)),
            // then subtract 1!
            limbs_[words_ - 1] &= top_mask_;
            uint64_t b1 = 1;
            for (size_t i = 0; i < words_ && b1 != 0; ++i) {
                uint64_t prev = limbs_[i];
                limbs_[i] = prev - b1;
                b1 = (prev < b1) ? 1 : 0;
            }
            limbs_[words_ - 1] &= top_mask_;
            // Normalize 2^p - 1 -> 0
            reduce_mersenne();
        }
    }

    uint64_t p_;
    size_t words_;
    unsigned top_bits_;
    uint64_t top_mask_;
    std::vector<uint64_t> limbs_;
    std::vector<uint64_t> prod_;
};

} // namespace llv
