#include "llv/ntt_engine.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace llv {

class ThreadPool {
public:
    explicit ThreadPool(unsigned num_threads)
        : num_threads_(std::max(1u, num_threads)) {
        if (num_threads_ > 1) {
            workers_.reserve(num_threads_ - 1);
            for (unsigned i = 1; i < num_threads_; ++i) {
                workers_.emplace_back([this]() { worker_loop(); });
            }
        }
    }

    ~ThreadPool() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
            ++epoch_;
        }
        cv_start_.notify_all();
        for (auto& t : workers_) {
            if (t.joinable()) t.join();
        }
    }

    template <typename Fn>
    void parallel_for(size_t count, Fn&& fn) {
        if (count == 0) return;
        if (num_threads_ == 1 || count == 1) {
            fn(0, count);
            return;
        }

        const unsigned active = static_cast<unsigned>(std::min<size_t>(num_threads_, count));
        auto task = [&](unsigned tid) {
            size_t begin = (count * tid) / active;
            size_t end = (count * (tid + 1)) / active;
            if (begin < end) {
                fn(begin, end);
            }
        };

        {
            std::lock_guard<std::mutex> lk(mu_);
            current_fn_ = [&](unsigned tid) { task(tid); };
            active_workers_ = active - 1;
            remaining_ = active - 1;
            ++epoch_;
        }
        cv_start_.notify_all();

        // Calling thread executes chunk 0
        task(0);

        std::unique_lock<std::mutex> lk(mu_);
        cv_done_.wait(lk, [&]() { return remaining_ == 0; });
    }

    unsigned size() const noexcept { return num_threads_; }

private:
    void worker_loop() {
        uint64_t my_epoch = 0;
        unsigned my_id = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            my_id = next_worker_id_++;
        }
        while (true) {
            std::function<void(unsigned)> fn;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_start_.wait(lk, [&]() { return stop_ || epoch_ != my_epoch; });
                if (stop_) return;
                my_epoch = epoch_;
                if (my_id <= active_workers_) {
                    fn = current_fn_;
                }
            }
            if (fn) {
                fn(my_id);
                std::lock_guard<std::mutex> lk(mu_);
                if (--remaining_ == 0) {
                    cv_done_.notify_one();
                }
            }
        }
    }

    unsigned num_threads_;
    std::vector<std::thread> workers_;
    std::mutex mu_;
    std::condition_variable cv_start_;
    std::condition_variable cv_done_;
    bool stop_ = false;
    uint64_t epoch_ = 0;
    unsigned next_worker_id_ = 1;
    unsigned active_workers_ = 0;
    unsigned remaining_ = 0;
    std::function<void(unsigned)> current_fn_;
};

namespace {

void build_1d_tables(size_t n, std::vector<uint64_t>& roots,
                     std::vector<uint64_t>& inv_roots,
                     std::vector<size_t>& bitrev) {
    roots.assign(n, 1);
    inv_roots.assign(n, 1);
    bitrev.assign(n, 0);

    size_t log_n = 0;
    while ((size_t{1} << log_n) < n) ++log_n;
    for (size_t i = 0; i < n; ++i) {
        size_t rev = 0;
        for (size_t b = 0; b < log_n; ++b) {
            if ((i >> b) & 1) rev |= size_t{1} << (log_n - 1 - b);
        }
        bitrev[i] = rev;
    }

    if (n <= 1) return;

    uint64_t w_n = pow_mod(GOLDILOCKS_G, (GOLDILOCKS_Q - 1ULL) / n);
    uint64_t inv_w_n = inv_mod(w_n);

    for (size_t half = 1; half < n; half <<= 1) {
        uint64_t step = pow_mod(w_n, n / (2 * half));
        uint64_t inv_step = pow_mod(inv_w_n, n / (2 * half));
        uint64_t cur = 1;
        uint64_t inv_cur = 1;
        for (size_t j = 0; j < half; ++j) {
            roots[half + j] = cur;
            inv_roots[half + j] = inv_cur;
            cur = mul_mod(cur, step);
            inv_cur = mul_mod(inv_cur, inv_step);
        }
    }
}

/// Gentleman-Sande DIF: natural order in -> bit-reversed order out.
inline void ntt_1d_dif(uint64_t* data, size_t n, const uint64_t* roots) noexcept {
    for (size_t half = n >> 1; half >= 1; half >>= 1) {
        const uint64_t* tw = roots + half;
        for (size_t i = 0; i < n; i += 2 * half) {
            uint64_t* p0 = data + i;
            uint64_t* p1 = p0 + half;
            for (size_t j = 0; j < half; ++j) {
                uint64_t u = p0[j];
                uint64_t v = p1[j];
                p0[j] = add_mod(u, v);
                p1[j] = mul_mod(sub_mod(u, v), tw[j]);
            }
        }
    }
}

/// Cooley-Tukey DIT without final scaling: bit-reversed order in -> natural order out.
inline void intt_1d_dit_unscaled(uint64_t* data, size_t n, const uint64_t* inv_roots) noexcept {
    for (size_t half = 1; half < n; half <<= 1) {
        const uint64_t* tw = inv_roots + half;
        for (size_t i = 0; i < n; i += 2 * half) {
            uint64_t* p0 = data + i;
            uint64_t* p1 = p0 + half;
            for (size_t j = 0; j < half; ++j) {
                uint64_t u = p0[j];
                uint64_t v = mul_mod(p1[j], tw[j]);
                p0[j] = add_mod(u, v);
                p1[j] = sub_mod(u, v);
            }
        }
    }
}

/// Cache-blocked 16x16 transpose: dst[c * rows + r] = src[r * cols + c]
void transpose_blocked(const uint64_t* src, uint64_t* dst,
                       size_t rows, size_t cols, ThreadPool& pool) {
    constexpr size_t B = 16;
    pool.parallel_for(rows, [&](size_t r_begin, size_t r_end) {
        for (size_t r0 = r_begin; r0 < r_end; r0 += B) {
            const size_t r_lim = std::min(r0 + B, r_end);
            for (size_t c0 = 0; c0 < cols; c0 += B) {
                const size_t c_lim = std::min(c0 + B, cols);
                for (size_t r = r0; r < r_lim; ++r) {
                    const uint64_t* srow = src + r * cols;
                    for (size_t c = c0; c < c_lim; ++c) {
                        dst[c * rows + r] = srow[c];
                    }
                }
            }
        }
    });
}

/// Cache-blocked 16x16 transpose with twiddle multiplication:
/// dst[r * cols + c] = src[c * rows + r] * w_N^(r * c)
/// Here src is cols x rows (C x R), dst is rows x cols (R x C).
void transpose_twiddle_c_to_r(const uint64_t* src, uint64_t* dst,
                              size_t R, size_t C,
                              const std::vector<uint64_t>& row_step,
                              ThreadPool& pool) {
    constexpr size_t B = 16;
    pool.parallel_for(R, [&](size_t r_begin, size_t r_end) {
        for (size_t r0 = r_begin; r0 < r_end; r0 += B) {
            const size_t r_lim = std::min(r0 + B, r_end);
            for (size_t c0 = 0; c0 < C; c0 += B) {
                const size_t c_lim = std::min(c0 + B, C);
                for (size_t c = c0; c < c_lim; ++c) {
                    const uint64_t step = row_step[c];
                    uint64_t tw = pow_mod(step, r0);
                    const uint64_t* scol = src + c * R;
                    for (size_t r = r0; r < r_lim; ++r) {
                        dst[r * C + c] = mul_mod(scol[r], tw);
                        tw = mul_mod(tw, step);
                    }
                }
            }
        }
    });
}

/// Cache-blocked 16x16 transpose with inverse twiddle multiplication:
/// dst[c * R + r] = src[r * C + c] * w_N^(-r * c)
void transpose_inv_twiddle_r_to_c(const uint64_t* src, uint64_t* dst,
                                  size_t R, size_t C,
                                  const std::vector<uint64_t>& inv_row_step,
                                  ThreadPool& pool) {
    constexpr size_t B = 16;
    pool.parallel_for(C, [&](size_t c_begin, size_t c_end) {
        for (size_t c0 = c_begin; c0 < c_end; c0 += B) {
            const size_t c_lim = std::min(c0 + B, c_end);
            for (size_t r0 = 0; r0 < R; r0 += B) {
                const size_t r_lim = std::min(r0 + B, R);
                for (size_t c = c0; c < c_lim; ++c) {
                    const uint64_t step = inv_row_step[c];
                    uint64_t tw = pow_mod(step, r0);
                    uint64_t* dcol = dst + c * R;
                    for (size_t r = r0; r < r_lim; ++r) {
                        dcol[r] = mul_mod(src[r * C + c], tw);
                        tw = mul_mod(tw, step);
                    }
                }
            }
        }
    });
}

/// Cache-blocked 16x16 transpose with scaling:
/// dst[r * C + c] = src[c * R + r] * scale
void transpose_scale_c_to_r(const uint64_t* src, uint64_t* dst,
                            size_t R, size_t C, uint64_t scale,
                            ThreadPool& pool) {
    constexpr size_t B = 16;
    pool.parallel_for(R, [&](size_t r_begin, size_t r_end) {
        for (size_t r0 = r_begin; r0 < r_end; r0 += B) {
            const size_t r_lim = std::min(r0 + B, r_end);
            for (size_t c0 = 0; c0 < C; c0 += B) {
                const size_t c_lim = std::min(c0 + B, C);
                for (size_t r = r0; r < r_lim; ++r) {
                    uint64_t* drow = dst + r * C;
                    for (size_t c = c0; c < c_lim; ++c) {
                        drow[c] = mul_mod(src[c * R + r], scale);
                    }
                }
            }
        }
    });
}

} // namespace

void ntt_1d_dit(uint64_t* data, size_t n, const uint64_t* roots, const size_t* bitrev) {
    for (size_t i = 0; i < n; ++i) {
        size_t j = bitrev[i];
        if (i < j) std::swap(data[i], data[j]);
    }
    for (size_t half = 1; half < n; half <<= 1) {
        const uint64_t* tw = roots + half;
        for (size_t i = 0; i < n; i += 2 * half) {
            uint64_t* p0 = data + i;
            uint64_t* p1 = p0 + half;
            for (size_t j = 0; j < half; ++j) {
                uint64_t u = p0[j];
                uint64_t v = mul_mod(p1[j], tw[j]);
                p0[j] = add_mod(u, v);
                p1[j] = sub_mod(u, v);
            }
        }
    }
}

void intt_1d_dit(uint64_t* data, size_t n, const uint64_t* inv_roots, const size_t* bitrev, uint64_t inv_n) {
    for (size_t i = 0; i < n; ++i) {
        size_t j = bitrev[i];
        if (i < j) std::swap(data[i], data[j]);
    }
    intt_1d_dit_unscaled(data, n, inv_roots);
    for (size_t i = 0; i < n; ++i) {
        data[i] = mul_mod(data[i], inv_n);
    }
}

FourStepNttEngine::FourStepNttEngine(const NttParams& params, unsigned threads)
    : params_(params),
      threads_(params.N < 32768 ? 1u : (threads == 0 ? std::max(1u, std::thread::hardware_concurrency()) : threads)),
      simd_level_(detect_simd_level()),
      pool_(std::make_unique<ThreadPool>(threads_)),
      buf_(params_.N, 0),
      tmp_(params_.N, 0) {
    build_1d_tables(params_.R, roots_R_, inv_roots_R_, bitrev_R_);
    build_1d_tables(params_.C, roots_C_, inv_roots_C_, bitrev_C_);

    uint64_t w_N = pow_mod(GOLDILOCKS_G, (GOLDILOCKS_Q - 1ULL) / params_.N);
    uint64_t inv_w_N = inv_mod(w_N);
    tw_row_step_.resize(params_.C);
    inv_tw_row_step_.resize(params_.C);
    uint64_t cur = 1;
    uint64_t inv_cur = 1;
    for (size_t c = 0; c < params_.C; ++c) {
        tw_row_step_[c] = cur;
        inv_tw_row_step_[c] = inv_cur;
        cur = mul_mod(cur, w_N);
        inv_cur = mul_mod(inv_cur, inv_w_N);
    }
    inv_N_ = inv_mod(params_.N);
}

FourStepNttEngine::~FourStepNttEngine() = default;

void FourStepNttEngine::init_s0(std::vector<uint64_t>& limbs) const {
    limbs.assign(params_.L, 0);
    limbs[0] = 4;
}

bool FourStepNttEngine::is_zero(const std::vector<uint64_t>& limbs) const noexcept {
    for (uint64_t v : limbs) {
        if (v != 0) return false;
    }
    return true;
}

uint64_t FourStepNttEngine::low64(const std::vector<uint64_t>& limbs) const noexcept {
    uint64_t res = 0;
    for (size_t i = 0; i < limbs.size() && i * params_.b < 64; ++i) {
        res |= (limbs[i] << (i * params_.b));
    }
    return res;
}

void FourStepNttEngine::carry_fold_sub2(uint64_t* conv_buf, std::vector<uint64_t>& limbs,
                                        uint64_t p, uint32_t b, uint64_t L,
                                        bool* mod_check_ok) {
    const uint64_t limb_mask = (1ULL << b) - 1ULL;
    const uint32_t top_bits = static_cast<uint32_t>(p - (L - 1) * b);
    const uint64_t top_mask = (1ULL << top_bits) - 1ULL;

    // Optional modular check in base m = 2^b - 1:
    // s_k^2 - 2 == s_{k+1} + q_k * (2^p - 1) (mod m)
    uint64_t pre_sum_mod = 0;
    uint64_t conv_sum_mod = 0;
    if (mod_check_ok) {
        uint64_t s = 0;
        for (size_t i = 0; i < L; ++i) {
            s += limbs[i];
        }
        pre_sum_mod = s % limb_mask;

        for (size_t i = 0; i < 2 * L; ++i) {
            conv_sum_mod = (conv_sum_mod + (conv_buf[i] % limb_mask)) % limb_mask;
        }
    }

    // 1. Carry propagation across [0, 2L) in base 2^b
    uint64_t carry = 0;
    for (size_t i = 0; i < 2 * L; ++i) {
#if defined(__SIZEOF_INT128__)
        __extension__ unsigned __int128 sum = static_cast<unsigned __int128>(conv_buf[i]) + carry;
        conv_buf[i] = static_cast<uint64_t>(sum) & limb_mask;
        carry = static_cast<uint64_t>(sum >> b);
#else
        uint64_t val = conv_buf[i] + carry;
        conv_buf[i] = val & limb_mask;
        carry = val >> b;
#endif
    }

    // 2. Mersenne fold: split at bit p -> S_lo + S_hi
    // S_lo in limbs[0..L-1], S_hi extracted from bits >= p.
    limbs.resize(L);
    uint64_t fold_carry = 0;
    uint64_t hi_sum_mod = 0;
    for (size_t j = 0; j < L; ++j) {
        uint64_t lo_part = (j < L - 1) ? conv_buf[j] : (conv_buf[j] & top_mask);
        uint64_t hi_low = conv_buf[L - 1 + j] >> top_bits;
        uint64_t hi_high = (L + j < 2 * L && top_bits < b)
            ? ((conv_buf[L + j] & top_mask) << (b - top_bits))
            : 0ULL;
        if (top_bits == b) {
            hi_high = (L + j < 2 * L) ? conv_buf[L + j] : 0ULL;
            hi_low = 0ULL;
        }
        uint64_t hi_part = hi_low | hi_high;
        if (mod_check_ok) {
            hi_sum_mod += hi_part;
        }

        uint64_t sum = lo_part + hi_part + fold_carry;
        limbs[j] = sum & limb_mask;
        fold_carry = sum >> b;
    }

    // Handle any bit >= p from fold_carry or limbs[L-1]
    uint64_t wrap = (limbs[L - 1] >> top_bits) + (fold_carry << (b - top_bits));
    limbs[L - 1] &= top_mask;
    if (wrap > 0) {
        if (mod_check_ok) {
            hi_sum_mod += wrap;
        }
        uint64_t c = wrap;
        for (size_t j = 0; j < L && c > 0; ++j) {
            uint64_t sum = limbs[j] + c;
            limbs[j] = sum & limb_mask;
            c = sum >> b;
        }
    }

    // 3. Subtract 2 modulo (2^p - 1)
    uint64_t borrow = 2;
    for (size_t j = 0; j < L && borrow > 0; ++j) {
        if (limbs[j] >= borrow) {
            limbs[j] -= borrow;
            borrow = 0;
        } else {
            limbs[j] = (limbs[j] + (1ULL << b)) - borrow;
            borrow = 1;
        }
    }
    if (borrow > 0) {
        // Wrapped below 0 mod 2^p: mask top limb to top_bits and subtract 1
        // because 2^p - 1 == 0 (mod 2^p - 1).
        limbs[L - 1] &= top_mask;
        if (mod_check_ok) {
            // Effectively added 2^p - 1
            hi_sum_mod = (hi_sum_mod + limb_mask - 1) % limb_mask;
        }
        uint64_t b1 = 1;
        for (size_t j = 0; j < L && b1 > 0; ++j) {
            if (limbs[j] >= b1) {
                limbs[j] -= b1;
                b1 = 0;
            } else {
                limbs[j] = (limbs[j] + (1ULL << b)) - b1;
                b1 = 1;
            }
        }
        limbs[L - 1] &= top_mask;
    }

    // 4. Canonicalize exact M_p = 2^p - 1 -> 0
    bool all_ones = (limbs[L - 1] == top_mask);
    if (all_ones) {
        for (size_t j = 0; j < L - 1; ++j) {
            if (limbs[j] != limb_mask) {
                all_ones = false;
                break;
            }
        }
    }
    if (all_ones) {
        std::fill(limbs.begin(), limbs.end(), 0ULL);
        if (mod_check_ok) {
            hi_sum_mod += 1;
        }
    }

    if (mod_check_ok) {
        uint64_t post_sum_mod = 0;
        for (size_t i = 0; i < L; ++i) {
            post_sum_mod += limbs[i];
        }
        post_sum_mod %= limb_mask;
        uint64_t mp_mod = (1ULL << (p % b)) - 1ULL;
        uint64_t lhs = (pre_sum_mod * pre_sum_mod) % limb_mask;
        bool conv_ok = (lhs == conv_sum_mod);
        uint64_t expected_conv_minus2 = (lhs + limb_mask - (2 % limb_mask)) % limb_mask;
        uint64_t rhs = (post_sum_mod + (hi_sum_mod % limb_mask) * mp_mod) % limb_mask;
        *mod_check_ok = conv_ok && (expected_conv_minus2 == rhs);
    }
}

void FourStepNttEngine::step(std::vector<uint64_t>& limbs, bool* mod_check_ok) {
    const size_t L = params_.L;
    const size_t N = params_.N;
    const size_t R = params_.R;
    const size_t C = params_.C;

    // 1. Copy limbs[0..L) into buf[0..L), zero buf[L..N)
    std::memcpy(buf_.data(), limbs.data(), L * sizeof(uint64_t));
    std::memset(buf_.data() + L, 0, (N - L) * sizeof(uint64_t));

    // 2. Transpose R x C -> C x R so each size-R column is contiguous, then run C size-R NTTs
    transpose_blocked(buf_.data(), tmp_.data(), R, C, *pool_);
    pool_->parallel_for(C, [&](size_t c_begin, size_t c_end) {
        for (size_t c = c_begin; c < c_end; ++c) {
            ntt_1d_dit(tmp_.data() + c * R, R, roots_R_.data(), bitrev_R_.data());
        }
    });

    // 3. Twiddle + cache-blocked transpose C x R -> R x C
    transpose_twiddle_c_to_r(tmp_.data(), buf_.data(), R, C, tw_row_step_, *pool_);

    // 4. Fused Row NTT (DIF) + Pointwise Square + Row INTT (DIT)
    pool_->parallel_for(R, [&](size_t r_begin, size_t r_end) {
        for (size_t r = r_begin; r < r_end; ++r) {
            uint64_t* row = buf_.data() + r * C;
            ntt_1d_dif(row, C, roots_C_.data());
            pointwise_square_mod(row, C, simd_level_);
            intt_1d_dit_unscaled(row, C, inv_roots_C_.data());
        }
    });

    // 5. Transpose + inverse twiddle R x C -> C x R, run C size-R INTTs, transpose & scale by 1/N
    transpose_inv_twiddle_r_to_c(buf_.data(), tmp_.data(), R, C, inv_tw_row_step_, *pool_);
    pool_->parallel_for(C, [&](size_t c_begin, size_t c_end) {
        for (size_t c = c_begin; c < c_end; ++c) {
            uint64_t* col = tmp_.data() + c * R;
            for (size_t i = 0; i < R; ++i) {
                size_t j = bitrev_R_[i];
                if (i < j) std::swap(col[i], col[j]);
            }
            intt_1d_dit_unscaled(col, R, inv_roots_R_.data());
        }
    });
    transpose_scale_c_to_r(tmp_.data(), buf_.data(), R, C, inv_N_, *pool_);

    // 6. Carry propagation, Mersenne fold, subtract 2, canonicalize
    carry_fold_sub2(buf_.data(), limbs, params_.p, params_.b, params_.L, mod_check_ok);
}

} // namespace llv
