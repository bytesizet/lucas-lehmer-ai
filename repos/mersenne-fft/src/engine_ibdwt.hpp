#pragma once

#include "engine.hpp"
#include "preflight.hpp"
#include "thread_pool.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

#if defined(_WIN32)
#include <malloc.h>
#endif

namespace llv {

template <typename T>
class AlignedBuffer {
public:
    AlignedBuffer() = default;
    explicit AlignedBuffer(size_t count) { allocate(count); }

    ~AlignedBuffer() { release(); }

    AlignedBuffer(const AlignedBuffer&) = delete;
    AlignedBuffer& operator=(const AlignedBuffer&) = delete;

    AlignedBuffer(AlignedBuffer&& other) noexcept
        : ptr_(other.ptr_), count_(other.count_) {
        other.ptr_ = nullptr;
        other.count_ = 0;
    }

    AlignedBuffer& operator=(AlignedBuffer&& other) noexcept {
        if (this != &other) {
            release();
            ptr_ = other.ptr_;
            count_ = other.count_;
            other.ptr_ = nullptr;
            other.count_ = 0;
        }
        return *this;
    }

    void allocate(size_t count) {
        release();
        if (count == 0) return;
        size_t bytes = count * sizeof(T);
        size_t aligned_bytes = ((bytes + 63) / 64) * 64;
#if defined(_WIN32)
        ptr_ = static_cast<T*>(_aligned_malloc(aligned_bytes, 64));
#else
        ptr_ = static_cast<T*>(std::aligned_alloc(64, aligned_bytes));
#endif
        if (!ptr_) throw std::bad_alloc();
        std::memset(ptr_, 0, bytes);
        count_ = count;
    }

    void release() noexcept {
        if (ptr_) {
#if defined(_WIN32)
            _aligned_free(ptr_);
#else
            std::free(ptr_);
#endif
            ptr_ = nullptr;
            count_ = 0;
        }
    }

    T* data() noexcept { return ptr_; }
    const T* data() const noexcept { return ptr_; }
    size_t size() const noexcept { return count_; }

    T& operator[](size_t i) noexcept { return ptr_[i]; }
    const T& operator[](size_t i) const noexcept { return ptr_[i]; }

private:
    T* ptr_ = nullptr;
    size_t count_ = 0;
};

struct alignas(16) Complex {
    double re;
    double im;
};

class FftPlan1D {
public:
    FftPlan1D() = default;
    explicit FftPlan1D(size_t n) { init(n); }

    void init(size_t n) {
        n_ = n;
        log_n_ = 0;
        while ((size_t{1} << log_n_) < n_) ++log_n_;

        bitrev_.resize(n_);
        for (size_t i = 0; i < n_; ++i) {
            size_t r = 0;
            size_t x = i;
            for (unsigned b = 0; b < log_n_; ++b) {
                r = (r << 1) | (x & 1);
                x >>= 1;
            }
            bitrev_[i] = r;
        }

        // Precompute twiddles for each stage: size 1 + 2 + 4 + ... + n/2 = n - 1
        tw_fwd_.resize(n_);
        tw_inv_.resize(n_);
        constexpr long double kTwoPi = 6.28318530717958647692528676655900577L;
        size_t offset = 0;
        for (size_t half = 1; half < n_; half <<= 1) {
            size_t len = half << 1;
            long double angle_step = kTwoPi / static_cast<long double>(len);
            for (size_t j = 0; j < half; ++j) {
                long double ang = angle_step * static_cast<long double>(j);
                double c = static_cast<double>(std::cos(ang));
                double s = static_cast<double>(std::sin(ang));
                tw_fwd_[offset + j] = {c, -s};
                tw_inv_[offset + j] = {c, s};
            }
            offset += half;
        }
    }

    void forward(Complex* a) const noexcept {
        transform(a, tw_fwd_.data());
    }

    void inverse(Complex* a) const noexcept {
        transform(a, tw_inv_.data());
    }

private:
    void transform(Complex* a, const Complex* tw) const noexcept {
        for (size_t i = 0; i < n_; ++i) {
            size_t j = bitrev_[i];
            if (i < j) {
                Complex tmp = a[i];
                a[i] = a[j];
                a[j] = tmp;
            }
        }

        size_t offset = 0;
        for (size_t half = 1; half < n_; half <<= 1) {
            size_t len = half << 1;
            const Complex* stage_tw = tw + offset;
            for (size_t i = 0; i < n_; i += len) {
                for (size_t j = 0; j < half; ++j) {
                    Complex u = a[i + j];
                    Complex v = a[i + j + half];
                    Complex w = stage_tw[j];
                    double tr = w.re * v.re - w.im * v.im;
                    double ti = w.re * v.im + w.im * v.re;
                    a[i + j] = {u.re + tr, u.im + ti};
                    a[i + j + half] = {u.re - tr, u.im - ti};
                }
            }
            offset += half;
        }
    }

    size_t n_ = 0;
    unsigned log_n_ = 0;
    std::vector<size_t> bitrev_;
    std::vector<Complex> tw_fwd_;
    std::vector<Complex> tw_inv_;
};

/// 4-step parallel real-FFT IBDWT engine for Lucas-Lehmer testing.
class IbdwtCpuEngine final : public SquaringEngine {
public:
    IbdwtCpuEngine(uint64_t p, uint64_t fft_len_override = 0, ThreadPool* pool = nullptr)
        : p_(p),
          n_(fft_len_override == 0 ? select_fft_len(p) : fft_len_override),
          owned_pool_(pool == nullptr ? std::make_unique<ThreadPool>() : nullptr),
          pool_(pool != nullptr ? pool : owned_pool_.get()) {
        if (p_ <= 2) {
            throw std::invalid_argument("IbdwtCpuEngine requires p > 2");
        }
        if (n_ < 16 || !is_power_of_two(n_)) {
            throw std::invalid_argument("FFT length N must be a power of 2 >= 16");
        }

        m_ = n_ / 2; // >= 8
        unsigned log_m = 0;
        while ((uint64_t{1} << log_m) < m_) ++log_m;
        unsigned log_r = log_m / 2;
        r_ = size_t{1} << log_r;
        c_ = static_cast<size_t>(m_) / r_;

        x_.allocate(static_cast<size_t>(n_));
        scratch_.allocate(static_cast<size_t>(m_));
        w_.allocate(static_cast<size_t>(n_));
        w_inv_.allocate(static_cast<size_t>(n_));
        tw4_.allocate(static_cast<size_t>(m_));
        tw_real_.allocate(static_cast<size_t>(m_ / 2 + 1));
        b_.resize(static_cast<size_t>(n_));

        b_lo_ = static_cast<unsigned>(p_ / n_);
        base_pair_[0] = std::ldexp(1.0, static_cast<int>(b_lo_));
        base_pair_[1] = std::ldexp(1.0, static_cast<int>(b_lo_ + 1));
        inv_base_pair_[0] = std::ldexp(1.0, -static_cast<int>(b_lo_));
        inv_base_pair_[1] = std::ldexp(1.0, -static_cast<int>(b_lo_ + 1));

        // Precompute variable-base limb widths and DWT weights without overflow
        const uint64_t q = p_ / n_;
        const uint64_t r = p_ % n_;
        constexpr long double kTwoPi = 6.28318530717958647692528676655900577L;

        uint64_t prev_c = 0;
        for (uint64_t j = 0; j < n_; ++j) {
            uint64_t rem_j = j * r;
            uint64_t ceil_rem = ((rem_j + n_ - 1) / n_) * n_;
            uint64_t frac_num = ceil_rem - rem_j; // in [0, n_ - 1]

            uint64_t rem_next = (j + 1) * r;
            uint64_t next_c = (j + 1) * q + (rem_next + n_ - 1) / n_;
            b_[static_cast<size_t>(j)] = static_cast<uint8_t>(next_c - prev_c);
            prev_c = next_c;

            long double exp_frac = static_cast<long double>(frac_num) / static_cast<long double>(n_);
            w_[static_cast<size_t>(j)] = static_cast<double>(std::exp2(exp_frac));
            w_inv_[static_cast<size_t>(j)] =
                static_cast<double>(std::exp2(-exp_frac) / static_cast<long double>(n_));
        }

        plan_r_.init(r_);
        plan_c_.init(c_);

        // 4-step twiddles: tw4_[col * R + k0] = exp(-2*pi*i * k0 * col / M)
        for (size_t col = 0; col < c_; ++col) {
            for (size_t k0 = 0; k0 < r_; ++k0) {
                long double ang = kTwoPi * static_cast<long double>(k0 * col) /
                                  static_cast<long double>(m_);
                tw4_[col * r_ + k0] = {
                    static_cast<double>(std::cos(ang)),
                    -static_cast<double>(std::sin(ang))
                };
            }
        }

        // Real-FFT unpack twiddles: tw_real_[k] = exp(-2*pi*i * k / N)
        for (size_t k = 0; k <= m_ / 2; ++k) {
            long double ang = kTwoPi * static_cast<long double>(k) /
                              static_cast<long double>(n_);
            tw_real_[k] = {
                static_cast<double>(std::cos(ang)),
                -static_cast<double>(std::sin(ang))
            };
        }

        init_four();
    }

    void init_four() override {
        std::memset(x_.data(), 0, static_cast<size_t>(n_) * sizeof(double));
        x_[0] = 4.0;
        // Canonicalize in case b_[0] <= 2 (e.g., tiny p with N=16)
        int64_t carry = 0;
        for (size_t j = 0; j < static_cast<size_t>(n_); ++j) {
            double val = x_[j] + static_cast<double>(carry);
            double r = std::nearbyint(val);
            double inv_b = inv_base_pair_[b_[j] - b_lo_];
            double b = base_pair_[b_[j] - b_lo_];
            double k = std::nearbyint(r * inv_b);
            x_[j] = r - k * b;
            carry = static_cast<int64_t>(k);
        }
        size_t j = 0;
        while (carry != 0) {
            double val = x_[j] + static_cast<double>(carry);
            double r = std::nearbyint(val);
            double inv_b = inv_base_pair_[b_[j] - b_lo_];
            double b = base_pair_[b_[j] - b_lo_];
            double k = std::nearbyint(r * inv_b);
            x_[j] = r - k * b;
            carry = static_cast<int64_t>(k);
            if (++j == static_cast<size_t>(n_)) j = 0;
        }
        max_roundoff_ = 0.0;
    }

    void square_sub_2() override {
        const size_t N = static_cast<size_t>(n_);
        const size_t M = static_cast<size_t>(m_);
        Complex* z = reinterpret_cast<Complex*>(x_.data());
        Complex* sc = scratch_.data();

        // 1. Apply DWT forward weights
        pool_->parallel_for(N, [&](size_t begin, size_t end) {
            for (size_t j = begin; j < end; ++j) {
                x_[j] *= w_[j];
            }
        });

        // 2. 4-step forward M-point complex FFT
        // 2a. Transpose z (R x C) -> sc (C x R)
        parallel_transpose(z, sc, r_, c_);

        // 2b. R-point FFTs on columns (now rows of sc) + 4-step twiddle
        pool_->parallel_for(c_, [&](size_t begin, size_t end) {
            for (size_t col = begin; col < end; ++col) {
                Complex* row = sc + col * r_;
                plan_r_.forward(row);
                const Complex* tw = tw4_.data() + col * r_;
                for (size_t k0 = 0; k0 < r_; ++k0) {
                    double ar = row[k0].re, ai = row[k0].im;
                    double wr = tw[k0].re, wi = tw[k0].im;
                    row[k0] = {ar * wr - ai * wi, ar * wi + ai * wr};
                }
            }
        });

        // 2c. Transpose sc (C x R) -> z (R x C)
        parallel_transpose(sc, z, c_, r_);

        // 2d. C-point FFTs on rows of z
        pool_->parallel_for(r_, [&](size_t begin, size_t end) {
            for (size_t k0 = begin; k0 < end; ++k0) {
                plan_c_.forward(z + k0 * c_);
            }
        });

        // 2e. Transpose z (R x C) -> sc (C x R) for natural frequency order
        parallel_transpose(z, sc, r_, c_);

        // 3. Pointwise real-FFT unpack, square, and repack
        {
            double x0 = sc[0].re + sc[0].im;
            double xm = sc[0].re - sc[0].im;
            double x0_sq = x0 * x0;
            double xm_sq = xm * xm;
            sc[0] = {x0_sq + xm_sq, x0_sq - xm_sq};

            const size_t half_m = M / 2;
            Complex z_mid = sc[half_m];
            // X[M/2] = conj(Z[M/2]); Z'[M/2] = 2 * conj(X[M/2]^2)
            double xr = z_mid.re, xi = -z_mid.im;
            double sq_r = xr * xr - xi * xi;
            double sq_i = 2.0 * xr * xi;
            sc[half_m] = {2.0 * sq_r, -2.0 * sq_i};

            pool_->parallel_for(half_m - 1, [&](size_t begin, size_t end) {
                for (size_t idx = begin; idx < end; ++idx) {
                    size_t k = idx + 1;
                    size_t mk = M - k;
                    Complex A = sc[k];
                    Complex B = {sc[mk].re, -sc[mk].im};

                    double er = 0.5 * (A.re + B.re);
                    double ei = 0.5 * (A.im + B.im);
                    double or_ = 0.5 * (A.im - B.im);
                    double oi_ = -0.5 * (A.re - B.re);

                    Complex W = tw_real_[k];
                    double wor = W.re * or_ - W.im * oi_;
                    double woi = W.re * oi_ + W.im * or_;

                    double xk_r = er + wor, xk_i = ei + woi;
                    double xmk_r = er - wor, xmk_i = ei - woi;

                    double xk_sq_r = xk_r * xk_r - xk_i * xk_i;
                    double xk_sq_i = 2.0 * xk_r * xk_i;

                    double xmk_sq_r = xmk_r * xmk_r - xmk_i * xmk_i;
                    double xmk_sq_i = 2.0 * xmk_r * xmk_i;

                    double ep_r = xk_sq_r + xmk_sq_r;
                    double ep_i = xk_sq_i + xmk_sq_i;

                    double diff_r = xk_sq_r - xmk_sq_r;
                    double diff_i = xk_sq_i - xmk_sq_i;

                    // Op = conj(W) * diff
                    double op_r = W.re * diff_r + W.im * diff_i;
                    double op_i = W.re * diff_i - W.im * diff_r;

                    // i * Op = {-op_i, op_r}
                    sc[k] = {ep_r - op_i, ep_i + op_r};
                    sc[mk] = {ep_r + op_i, -(ep_i - op_r)};
                }
            });
        }

        // 4. 4-step inverse M-point complex FFT
        // 4a. Transpose sc (C x R) -> z (R x C)
        parallel_transpose(sc, z, c_, r_);

        // 4b. C-point IFFTs on rows of z
        pool_->parallel_for(r_, [&](size_t begin, size_t end) {
            for (size_t k0 = begin; k0 < end; ++k0) {
                plan_c_.inverse(z + k0 * c_);
            }
        });

        // 4c. Transpose z (R x C) -> sc (C x R)
        parallel_transpose(z, sc, r_, c_);

        // 4d. Conjugate 4-step twiddle + R-point IFFTs on rows of sc
        pool_->parallel_for(c_, [&](size_t begin, size_t end) {
            for (size_t col = begin; col < end; ++col) {
                Complex* row = sc + col * r_;
                const Complex* tw = tw4_.data() + col * r_;
                for (size_t k0 = 0; k0 < r_; ++k0) {
                    double ar = row[k0].re, ai = row[k0].im;
                    double wr = tw[k0].re, wi = -tw[k0].im; // conjugate
                    row[k0] = {ar * wr - ai * wi, ar * wi + ai * wr};
                }
                plan_r_.inverse(row);
            }
        });

        // 4e. Transpose sc (C x R) -> z (R x C) back to natural order
        parallel_transpose(sc, z, c_, r_);

        // 5. Inverse weights, -2 subtraction, and carry propagation
        pool_->parallel_for(N, [&](size_t begin, size_t end) {
            for (size_t j = begin; j < end; ++j) {
                x_[j] *= w_inv_[j];
            }
        });
        x_[0] -= 2.0;

        double carry = 0.0;
        double local_max_err = max_roundoff_;
        for (size_t j = 0; j < N; ++j) {
            double val = x_[j] + carry;
            double r = std::nearbyint(val);
            double err = std::abs(val - r);
            if (err > local_max_err) local_max_err = err;
            unsigned idx = b_[j] - b_lo_;
            double k = std::nearbyint(r * inv_base_pair_[idx]);
            x_[j] = r - k * base_pair_[idx];
            carry = k;
        }
        max_roundoff_ = local_max_err;

        // Wrap carry from N-1 back to 0 until carry == 0
        size_t j = 0;
        while (carry != 0.0) {
            double val = x_[j] + carry;
            double r = std::nearbyint(val);
            unsigned idx = b_[j] - b_lo_;
            double k = std::nearbyint(r * inv_base_pair_[idx]);
            x_[j] = r - k * base_pair_[idx];
            carry = k;
            if (++j == N) j = 0;
        }
    }

    bool is_zero() const override {
        auto limbs = canonical_limbs();
        return is_zero_limbs(limbs);
    }

    double max_roundoff() const override { return max_roundoff_; }
    void reset_max_roundoff() override { max_roundoff_ = 0.0; }

    uint64_t residue_64() const override {
        auto limbs = canonical_limbs();
        if (is_zero_limbs(limbs)) return 0;

        uint64_t res = 0;
        unsigned bit_pos = 0;
        const size_t N = static_cast<size_t>(n_);
        for (size_t j = 0; j < N && bit_pos < 64; ++j) {
            uint64_t val = static_cast<uint64_t>(limbs[j]);
            res |= (val << bit_pos);
            bit_pos += b_[j];
        }
        return res;
    }

    uint64_t fft_len() const override { return n_; }

    std::span<const std::byte> raw_state() const override {
        return std::as_bytes(std::span<const double>(x_.data(), x_.size()));
    }

    void load_state(std::span<const std::byte> bytes) override {
        if (bytes.size() != static_cast<size_t>(n_) * sizeof(double)) {
            throw std::runtime_error("IbdwtCpuEngine: invalid state size");
        }
        std::memcpy(x_.data(), bytes.data(), bytes.size());
    }

    void set_max_roundoff(double v) noexcept { max_roundoff_ = v; }

private:
    void parallel_transpose(const Complex* src, Complex* dst, size_t rows, size_t cols) const {
        constexpr size_t kTile = 16;
        const size_t row_tiles = (rows + kTile - 1) / kTile;
        pool_->parallel_for(row_tiles, [&](size_t begin_rt, size_t end_rt) {
            for (size_t rt = begin_rt; rt < end_rt; ++rt) {
                size_t r0 = rt * kTile;
                size_t r1 = std::min(r0 + kTile, rows);
                for (size_t c0 = 0; c0 < cols; c0 += kTile) {
                    size_t c1 = std::min(c0 + kTile, cols);
                    for (size_t r = r0; r < r1; ++r) {
                        for (size_t c = c0; c < c1; ++c) {
                            dst[c * rows + r] = src[r * cols + c];
                        }
                    }
                }
            }
        });
    }

    std::vector<int64_t> canonical_limbs() const {
        const size_t N = static_cast<size_t>(n_);
        std::vector<int64_t> limbs(N);
        int64_t carry = 0;
        for (size_t j = 0; j < N; ++j) {
            int64_t v = static_cast<int64_t>(std::llround(x_[j])) + carry;
            int64_t B = int64_t{1} << b_[j];
            int64_t rem = v & (B - 1);
            carry = (v - rem) >> b_[j];
            limbs[j] = rem;
        }
        size_t j = 0;
        while (carry != 0) {
            int64_t v = limbs[j] + carry;
            int64_t B = int64_t{1} << b_[j];
            int64_t rem = v & (B - 1);
            carry = (v - rem) >> b_[j];
            limbs[j] = rem;
            if (++j == N) j = 0;
        }
        return limbs;
    }

    bool is_zero_limbs(const std::vector<int64_t>& limbs) const noexcept {
        bool all_zero = true;
        bool all_max = true;
        const size_t N = static_cast<size_t>(n_);
        for (size_t j = 0; j < N; ++j) {
            int64_t v = limbs[j];
            int64_t max_v = (int64_t{1} << b_[j]) - 1;
            if (v != 0) all_zero = false;
            if (v != max_v) all_max = false;
            if (!all_zero && !all_max) return false;
        }
        return all_zero || all_max;
    }

    uint64_t p_;
    uint64_t n_;
    uint64_t m_;
    size_t r_ = 0;
    size_t c_ = 0;
    unsigned b_lo_ = 0;
    double base_pair_[2]{};
    double inv_base_pair_[2]{};
    double max_roundoff_ = 0.0;

    std::unique_ptr<ThreadPool> owned_pool_;
    ThreadPool* pool_;

    AlignedBuffer<double> x_;
    AlignedBuffer<Complex> scratch_;
    AlignedBuffer<double> w_;
    AlignedBuffer<double> w_inv_;
    AlignedBuffer<Complex> tw4_;
    AlignedBuffer<Complex> tw_real_;
    std::vector<uint8_t> b_;
    FftPlan1D plan_r_;
    FftPlan1D plan_c_;
};

} // namespace llv
