#include "engine/scalar_ntt_backend.hpp"
#include "engine/goldilocks.hpp"
#include "engine/hash.hpp"

#include <algorithm>
#include <stdexcept>

namespace llv::engine {

ScalarNttBackend::ScalarNttBackend(const preflight::NttParams& params)
    : params_(params),
      buf_(params.N, 0ULL) {
    const uint64_t N = params_.N;
    const uint64_t w_fwd = goldilocks::root_of_unity(N);
    const uint64_t w_inv = goldilocks::inv(w_fwd);
    n_inv_ = goldilocks::inv(N);

    // Precompute twiddle factors per stage (half-size = 1, 2, 4, ..., N/2).
    // Store flat or compute per stage; flat array of size N/2 per direction?
    // Actually, for stage with len = 2*half, we need w_len^j for j = 0..half-1.
    // Since N can be 2^24, precomputing N/2 roots for the last stage (and striding) takes N/2 * 8 bytes.
    // Even better: for ScalarNttBackend, we can store just stage_roots[log2(N)] or a flat N/2 table!
    // Wait: w_len = w_N^(N / (2*half)), so w_len^j = w_N^(j * (N / (2*half))).
    // Let's store roots_fwd_ of size N/2 with w_N^0, w_N^1, ..., w_N^(N/2 - 1).
    const size_t half_n = static_cast<size_t>(N / 2);
    roots_fwd_.resize(half_n);
    roots_inv_.resize(half_n);
    uint64_t cur_fwd = 1ULL;
    uint64_t cur_inv = 1ULL;
    for (size_t i = 0; i < half_n; ++i) {
        roots_fwd_[i] = cur_fwd;
        roots_inv_[i] = cur_inv;
        cur_fwd = goldilocks::mul(cur_fwd, w_fwd);
        cur_inv = goldilocks::mul(cur_inv, w_inv);
    }

    set_initial_four();
}

void ScalarNttBackend::set_initial_four() {
    std::fill(buf_.begin(), buf_.end(), 0ULL);
    if (params_.L > 0) {
        buf_[0] = 4ULL;
    }
}

void ScalarNttBackend::set_limbs(const std::vector<uint64_t>& limbs) {
    if (limbs.size() != params_.L) {
        throw std::invalid_argument("set_limbs: limb count mismatch");
    }
    std::copy(limbs.begin(), limbs.end(), buf_.begin());
    std::fill(buf_.begin() + static_cast<std::ptrdiff_t>(params_.L), buf_.end(), 0ULL);
}

std::vector<uint64_t> ScalarNttBackend::get_limbs() const {
    return std::vector<uint64_t>(
        buf_.begin(),
        buf_.begin() + static_cast<std::ptrdiff_t>(params_.L));
}

void ScalarNttBackend::ntt_forward(std::vector<uint64_t>& a) const {
    const size_t N = static_cast<size_t>(params_.N);
    // Bit-reversal permutation
    for (size_t i = 1, j = 0; i < N; ++i) {
        size_t bit = N >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }

    // Cooley-Tukey DIT butterflies
    for (size_t half = 1; half < N; half <<= 1) {
        const size_t len = half << 1;
        const size_t stride = N / len;
        for (size_t i = 0; i < N; i += len) {
            for (size_t j = 0; j < half; ++j) {
                const uint64_t w = roots_fwd_[j * stride];
                const uint64_t u = a[i + j];
                const uint64_t v = goldilocks::mul(a[i + j + half], w);
                a[i + j] = goldilocks::add(u, v);
                a[i + j + half] = goldilocks::sub(u, v);
            }
        }
    }
}

void ScalarNttBackend::ntt_inverse(std::vector<uint64_t>& a) const {
    const size_t N = static_cast<size_t>(params_.N);
    // Bit-reversal permutation
    for (size_t i = 1, j = 0; i < N; ++i) {
        size_t bit = N >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }

    // Cooley-Tukey DIT butterflies with inverse roots
    for (size_t half = 1; half < N; half <<= 1) {
        const size_t len = half << 1;
        const size_t stride = N / len;
        for (size_t i = 0; i < N; i += len) {
            for (size_t j = 0; j < half; ++j) {
                const uint64_t w = roots_inv_[j * stride];
                const uint64_t u = a[i + j];
                const uint64_t v = goldilocks::mul(a[i + j + half], w);
                a[i + j] = goldilocks::add(u, v);
                a[i + j + half] = goldilocks::sub(u, v);
            }
        }
    }

    for (size_t i = 0; i < N; ++i) {
        a[i] = goldilocks::mul(a[i], n_inv_);
    }
}

void ScalarNttBackend::carry_fold_sub2(
    const preflight::NttParams& params,
    std::vector<uint64_t>& buf) {
    const size_t L = static_cast<size_t>(params.L);
    const uint32_t b = params.limb_bits;
    const uint64_t mask_b = (1ULL << b) - 1ULL;

    // 1. Base-2^b carry propagation across 2*L coefficients
    uint64_t carry = 0;
    const size_t conv_len = std::min(buf.size(), 2 * L);
    for (size_t i = 0; i < conv_len; ++i) {
        const goldilocks::uint128_t total =
            static_cast<goldilocks::uint128_t>(buf[i]) + carry;
        buf[i] = static_cast<uint64_t>(total & mask_b);
        carry = static_cast<uint64_t>(total >> b);
    }

    // 2. Fold mod (2^p - 1) in-place: split into low (p bits) + high (bits >= p)
    const uint32_t r = static_cast<uint32_t>(params.p - static_cast<uint64_t>(L - 1) * b);
    const uint64_t mask_r = (1ULL << r) - 1ULL;

    uint64_t add_carry = 0;
    for (size_t j = 0; j < L; ++j) {
        const uint64_t low_j = (j + 1 < L) ? buf[j] : (buf[L - 1] & mask_r);
        const uint64_t lo_part = buf[L - 1 + j] >> r;
        const uint64_t hi_src = (L + j < conv_len) ? buf[L + j] : 0ULL;
        const uint64_t hi_part = (hi_src & mask_r) << (b - r);
        const uint64_t high_j = (lo_part | hi_part) & mask_b;

        const uint64_t sum = low_j + high_j + add_carry;
        buf[j] = sum & mask_b;
        add_carry = sum >> b;
    }

    // Fused zeroing of consumed upper convolution coefficients
    if (conv_len > L) {
        std::fill(
            buf.begin() + static_cast<std::ptrdiff_t>(L),
            buf.begin() + static_cast<std::ptrdiff_t>(conv_len),
            0ULL);
    }

    // Wrap any overflow above bit p back into bit 0
    uint64_t extra_carry = (buf[L - 1] >> r) + (add_carry << (b - r));
    buf[L - 1] &= mask_r;

    for (size_t j = 0; j < L && extra_carry > 0; ++j) {
        const uint64_t sum = buf[j] + extra_carry;
        buf[j] = sum & mask_b;
        extra_carry = sum >> b;
    }
    if (extra_carry > 0 || (buf[L - 1] >> r) > 0) {
        const uint64_t wrap = (buf[L - 1] >> r) + (extra_carry << (b - r));
        buf[L - 1] &= mask_r;
        uint64_t c = wrap;
        for (size_t j = 0; j < L && c > 0; ++j) {
            const uint64_t sum = buf[j] + c;
            buf[j] = sum & mask_b;
            c = sum >> b;
        }
    }

    // 3. Canonicalize 2^p - 1 -> 0 before subtracting 2
    bool all_ones = (buf[L - 1] == mask_r);
    if (all_ones) {
        for (size_t j = 0; j + 1 < L; ++j) {
            if (buf[j] != mask_b) {
                all_ones = false;
                break;
            }
        }
        if (all_ones) {
            std::fill(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(L), 0ULL);
        }
    }

    // 4. Subtract 2 mod (2^p - 1)
    bool upper_zero = true;
    for (size_t j = 1; j < L; ++j) {
        if (buf[j] != 0ULL) {
            upper_zero = false;
            break;
        }
    }

    if (upper_zero && buf[0] < 2ULL) {
        // v in {0, 1} -> v + (2^p - 1) - 2
        const uint64_t v = buf[0];
        if (L == 1) {
            buf[0] = mask_r - (2ULL - v);
        } else {
            buf[0] = mask_b - (2ULL - v);
            for (size_t j = 1; j + 1 < L; ++j) {
                buf[j] = mask_b;
            }
            buf[L - 1] = mask_r;
        }
    } else {
        uint64_t borrow = 2ULL;
        for (size_t j = 0; j < L && borrow > 0; ++j) {
            if (buf[j] >= borrow) {
                buf[j] -= borrow;
                borrow = 0;
            } else {
                buf[j] = (buf[j] + (1ULL << b)) - borrow;
                borrow = 1ULL;
            }
        }
    }
}

void ScalarNttBackend::step() {
    ntt_forward(buf_);
    for (size_t i = 0; i < buf_.size(); ++i) {
        buf_[i] = goldilocks::mul(buf_[i], buf_[i]);
    }
    ntt_inverse(buf_);

    carry_fold_sub2(params_, buf_);
}

bool ScalarNttBackend::is_zero() const {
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

uint64_t ScalarNttBackend::residue_hash64() const {
    return hash::fnv1a_64(std::span<const uint64_t>(buf_.data(), static_cast<size_t>(params_.L)));
}

std::array<uint8_t, 32> ScalarNttBackend::residue_hash256() const {
    return hash::sha256_limbs(std::span<const uint64_t>(buf_.data(), static_cast<size_t>(params_.L)));
}

} // namespace llv::engine
