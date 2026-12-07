#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <vector>

#include "llv/goldilocks.hpp"
#include "llv/math_utils.hpp"

namespace llv {

/// 64-byte aligned allocator for SIMD-friendly NTT buffers.
template <typename T, size_t Alignment = 64>
struct AlignedAllocator {
    using value_type = T;

    AlignedAllocator() noexcept = default;
    template <typename U>
    AlignedAllocator(const AlignedAllocator<U, Alignment>&) noexcept {}

    T* allocate(size_t n) {
        if (n == 0) return nullptr;
        size_t bytes = n * sizeof(T);
        void* ptr = ::operator new(bytes, std::align_val_t(Alignment));
        return static_cast<T*>(ptr);
    }

    void deallocate(T* p, size_t) noexcept {
        ::operator delete(p, std::align_val_t(Alignment));
    }

    template <typename U>
    struct rebind {
        using other = AlignedAllocator<U, Alignment>;
    };
};

template <typename T, typename U, size_t A>
bool operator==(const AlignedAllocator<T, A>&, const AlignedAllocator<U, A>&) noexcept {
    return true;
}

template <typename T, typename U, size_t A>
bool operator!=(const AlignedAllocator<T, A>&, const AlignedAllocator<U, A>&) noexcept {
    return false;
}

using AlignedU64Vec = std::vector<uint64_t, AlignedAllocator<uint64_t, 64>>;

class ThreadPool;

/// 1D NTT / INTT helpers (exposed for unit testing).
void ntt_1d_dit(uint64_t* data, size_t n, const uint64_t* roots, const size_t* bitrev);
void intt_1d_dit(uint64_t* data, size_t n, const uint64_t* inv_roots, const size_t* bitrev, uint64_t inv_n);

/// Four-step NTT engine for Lucas-Lehmer squaring modulo M_p = 2^p - 1.
class FourStepNttEngine {
public:
    FourStepNttEngine(const NttParams& params, unsigned threads);
    ~FourStepNttEngine();

    FourStepNttEngine(const FourStepNttEngine&) = delete;
    FourStepNttEngine& operator=(const FourStepNttEngine&) = delete;

    /// Initialize limbs to s_0 = 4.
    void init_s0(std::vector<uint64_t>& limbs) const;

    /// Perform one Lucas-Lehmer step: limbs = (limbs^2 - 2) mod (2^p - 1).
    /// If mod_check_ok is non-null, verifies the base-(2^b - 1) modular invariant.
    void step(std::vector<uint64_t>& limbs, bool* mod_check_ok = nullptr);

    /// Returns true iff all limbs[0..L) are zero.
    bool is_zero(const std::vector<uint64_t>& limbs) const noexcept;

    /// Low 64 bits of canonical residue.
    uint64_t low64(const std::vector<uint64_t>& limbs) const noexcept;

    /// Standalone carry + Mersenne fold + (-2) + canonicalize (exposed for unit tests).
    static void carry_fold_sub2(uint64_t* conv_buf, std::vector<uint64_t>& limbs,
                                uint64_t p, uint32_t b, uint64_t L,
                                bool* mod_check_ok = nullptr);

    const NttParams& params() const noexcept { return params_; }
    SimdLevel simd_level() const noexcept { return simd_level_; }
    unsigned threads() const noexcept { return threads_; }

private:
    NttParams params_;
    unsigned threads_;
    SimdLevel simd_level_;
    std::unique_ptr<ThreadPool> pool_;

    AlignedU64Vec buf_;
    AlignedU64Vec tmp_;

    // Precomputed 1D NTT tables for R and C
    std::vector<uint64_t> roots_R_;
    std::vector<uint64_t> inv_roots_R_;
    std::vector<size_t> bitrev_R_;

    std::vector<uint64_t> roots_C_;
    std::vector<uint64_t> inv_roots_C_;
    std::vector<size_t> bitrev_C_;

    // Row-wise twiddle base powers: w_N^c and w_N^(-c) for c in [0, C)
    // Used via row recurrence to save memory bandwidth.
    std::vector<uint64_t> tw_row_step_;
    std::vector<uint64_t> inv_tw_row_step_;
    uint64_t inv_N_ = 1;
};

} // namespace llv
