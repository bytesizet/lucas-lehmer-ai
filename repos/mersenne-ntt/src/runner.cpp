#include "llv/runner.hpp"
#include "llv/checkpoint.hpp"
#include "llv/math_utils.hpp"
#include "llv/ntt_engine.hpp"
#include "llv/platform.hpp"

#include <chrono>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace llv {

namespace {

std::string to_hex16(uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
    return std::string(buf);
}

std::string format_duration(double sec) {
    if (sec < 0.0) sec = 0.0;
    uint64_t total = static_cast<uint64_t>(sec + 0.5);
    uint64_t days = total / 86400;
    total %= 86400;
    uint64_t hrs = total / 3600;
    total %= 3600;
    uint64_t mins = total / 60;
    uint64_t secs = total % 60;
    std::ostringstream oss;
    if (days > 0) oss << days << "d ";
    oss << std::setfill('0') << std::setw(2) << hrs << ":"
        << std::setw(2) << mins << ":"
        << std::setw(2) << secs;
    return oss.str();
}

bool validate_limbs_canonical(const std::vector<uint64_t>& limbs, uint64_t p, uint32_t b, uint64_t L) noexcept {
    if (limbs.size() != L) return false;
    const uint64_t mask = (1ULL << b) - 1ULL;
    const uint32_t top_bits = static_cast<uint32_t>(p - (L - 1) * b);
    const uint64_t top_mask = (1ULL << top_bits) - 1ULL;
    for (size_t i = 0; i + 1 < L; ++i) {
        if (limbs[i] > mask) return false;
    }
    if (limbs[L - 1] > top_mask) return false;
    return true;
}

RunResult run_ll_loop(const NttParams& params,
                      std::vector<uint64_t>& limbs,
                      uint64_t start_iter,
                      const RunOptions& opts) {
    install_signal_handlers();
    reset_stop_requested();

    FourStepNttEngine engine(params, opts.threads);
    const uint64_t total_iters = params.p - 2;

    using clock = std::chrono::steady_clock;
    auto t_start = clock::now();
    auto t_last_ckpt = t_start;
    int next_slot = 0;

    // Gerbicz-Li shadow state
    uint64_t shadow_iter = start_iter;
    std::vector<uint64_t> shadow_limbs = limbs;
    uint64_t shadow_crc = crc64_xz(shadow_limbs.data(), shadow_limbs.size() * sizeof(uint64_t));

    uint64_t iter = start_iter;
    while (iter < total_iters) {
        const bool do_check = (opts.check_every_iters > 0) && ((iter - start_iter) % opts.check_every_iters == 0);
        bool mod_ok = true;
        engine.step(limbs, do_check ? &mod_ok : nullptr);
        ++iter;

        if (do_check) {
            uint64_t cur_shadow_crc = crc64_xz(shadow_limbs.data(), shadow_limbs.size() * sizeof(uint64_t));
            bool bounds_ok = validate_limbs_canonical(limbs, params.p, params.b, params.L);
            if (!mod_ok || !bounds_ok || cur_shadow_crc != shadow_crc) {
                std::cerr << "[WARN] Gerbicz-Li / state consistency check failed at iter "
                          << iter << "; rolling back to iter " << shadow_iter << "\n";
                if (cur_shadow_crc != shadow_crc) {
                    throw std::runtime_error("Shadow checkpoint RAM corruption detected; cannot roll back safely");
                }
                limbs = shadow_limbs;
                iter = shadow_iter;
                continue;
            }
            shadow_iter = iter;
            shadow_limbs = limbs;
            shadow_crc = crc64_xz(shadow_limbs.data(), shadow_limbs.size() * sizeof(uint64_t));
        }

        auto now = clock::now();
        if (stop_requested()) {
            CheckpointData ckpt{params.p, iter, params.b, params.L, params.N, limbs};
            auto slot_path = checkpoint_slot_path(opts.checkpoint_dir, params.p, next_slot);
            write_checkpoint(slot_path, ckpt);
            if (!opts.json) {
                std::cerr << "\nInterrupted at iter " << iter << "/" << total_iters
                          << "; checkpoint saved to " << slot_path.string() << "\n";
            }
            double elapsed = std::chrono::duration<double>(now - t_start).count();
            return RunResult{
                params.p,
                false,
                iter,
                to_hex16(engine.low64(limbs)),
                elapsed,
                params.N,
                params.b,
                2
            };
        }

        if (opts.checkpoint_every_sec > 0) {
            double since_ckpt = std::chrono::duration<double>(now - t_last_ckpt).count();
            if (since_ckpt >= static_cast<double>(opts.checkpoint_every_sec)) {
                CheckpointData ckpt{params.p, iter, params.b, params.L, params.N, limbs};
                auto slot_path = checkpoint_slot_path(opts.checkpoint_dir, params.p, next_slot);
                write_checkpoint(slot_path, ckpt);
                next_slot ^= 1;
                t_last_ckpt = now;
            }
        }
    }

    auto t_end = clock::now();
    double elapsed = std::chrono::duration<double>(t_end - t_start).count();
    bool is_prime = engine.is_zero(limbs);
    std::string res_hex = to_hex16(engine.low64(limbs));

    return RunResult{
        params.p,
        is_prime,
        iter,
        res_hex,
        elapsed,
        params.N,
        params.b,
        is_prime ? 0 : 1
    };
}

} // namespace

std::string format_result_json(const RunResult& res) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    oss << "{"
        << "\"p\":" << res.p << ","
        << "\"is_prime\":" << (res.is_prime ? "true" : "false") << ","
        << "\"iterations\":" << res.iterations << ","
        << "\"residue_hex\":\"" << res.residue_hex << "\","
        << "\"elapsed_sec\":" << res.elapsed_sec << ","
        << "\"ntt_len\":" << res.ntt_len << ","
        << "\"limb_bits\":" << res.limb_bits
        << "}";
    return oss.str();
}

RunResult run_test(uint64_t p, const RunOptions& opts) {
    if (p <= 2) {
        throw std::invalid_argument("Exponent p must be an odd prime >= 3");
    }

    if (!is_prime_u64(p)) {
        return RunResult{
            p,
            false,
            0,
            "0000000000000000",
            0.0,
            0,
            0,
            1
        };
    }

    NttParams params = select_ntt_params(p, opts.limb_bits);
    std::vector<uint64_t> limbs(params.L, 0);
    limbs[0] = 4;

    return run_ll_loop(params, limbs, 0, opts);
}

RunResult run_resume(const std::filesystem::path& ckpt_path, const RunOptions& opts) {
    CheckpointData ckpt = read_checkpoint(ckpt_path);
    if (ckpt.p <= 2 || !is_prime_u64(ckpt.p)) {
        throw std::runtime_error("Checkpoint exponent p is not an odd prime >= 3");
    }
    if (opts.limb_bits.has_value() && *opts.limb_bits != ckpt.b) {
        throw std::invalid_argument("--limb-bits does not match checkpoint limb_bits");
    }

    NttParams params = select_ntt_params(ckpt.p, ckpt.b);
    if (params.L != ckpt.L || params.N != ckpt.N) {
        throw std::runtime_error("Checkpoint parameters (L, N) are inconsistent with p and b");
    }
    if (ckpt.iter > ckpt.p - 2) {
        throw std::runtime_error("Checkpoint iteration exceeds p - 2");
    }
    if (!validate_limbs_canonical(ckpt.limbs, ckpt.p, ckpt.b, ckpt.L)) {
        throw std::runtime_error("Checkpoint limbs are out of range");
    }

    return run_ll_loop(params, ckpt.limbs, ckpt.iter, opts);
}

RunResult run_bench(uint64_t p, const RunOptions& opts) {
    if (p < 3) {
        throw std::invalid_argument("Exponent p must be >= 3");
    }

    NttParams params = select_ntt_params(p, opts.limb_bits);
    FourStepNttEngine engine(params, opts.threads);
    std::vector<uint64_t> limbs;
    engine.init_s0(limbs);

    constexpr uint64_t kBenchIters = 20;
    install_signal_handlers();
    reset_stop_requested();

    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    uint64_t done = 0;
    for (uint64_t i = 0; i < kBenchIters; ++i) {
        engine.step(limbs);
        ++done;
        if (stop_requested()) break;
    }
    auto t1 = clock::now();
    double elapsed = std::chrono::duration<double>(t1 - t0).count();
    double iter_per_sec = (elapsed > 0.0) ? (static_cast<double>(done) / elapsed) : 0.0;
    double eta_sec = (iter_per_sec > 0.0) ? (static_cast<double>(p - 2) / iter_per_sec) : 0.0;

    if (!opts.json) {
        std::cout << "llv bench p=" << p
                  << " | b=" << params.b
                  << " L=" << params.L
                  << " N=" << params.N << " (" << params.R << "x" << params.C << ")"
                  << " | threads=" << engine.threads()
                  << " simd=" << simd_level_name(engine.simd_level()) << "\n";
        std::cout << std::fixed << std::setprecision(2)
                  << "Completed " << done << " iterations in " << elapsed << " s"
                  << " (" << iter_per_sec << " iter/s)"
                  << " | ETA for " << (p - 2) << " iters: " << format_duration(eta_sec) << "\n";
    }

    return RunResult{
        p,
        false,
        done,
        to_hex16(engine.low64(limbs)),
        elapsed,
        params.N,
        params.b,
        stop_requested() ? 2 : 0
    };
}

int run_info(const std::filesystem::path& ckpt_path, bool json) {
    CheckpointData ckpt = read_checkpoint(ckpt_path);
    uint64_t low64 = 0;
    for (size_t i = 0; i < ckpt.limbs.size() && i * ckpt.b < 64; ++i) {
        low64 |= (ckpt.limbs[i] << (i * ckpt.b));
    }
    uint64_t total = (ckpt.p >= 2) ? (ckpt.p - 2) : 0;
    double pct = (total > 0) ? (100.0 * static_cast<double>(ckpt.iter) / static_cast<double>(total)) : 0.0;

    if (json) {
        std::cout << std::fixed << std::setprecision(4)
                  << "{"
                  << "\"p\":" << ckpt.p << ","
                  << "\"iter\":" << ckpt.iter << ","
                  << "\"total_iters\":" << total << ","
                  << "\"progress_pct\":" << pct << ","
                  << "\"limb_bits\":" << ckpt.b << ","
                  << "\"limbs\":" << ckpt.L << ","
                  << "\"ntt_len\":" << ckpt.N << ","
                  << "\"residue_hex\":\"" << to_hex16(low64) << "\""
                  << "}\n";
    } else {
        std::cout << "Checkpoint: " << ckpt_path.string() << "\n"
                  << "  p          : " << ckpt.p << "\n"
                  << std::fixed << std::setprecision(2)
                  << "  iteration  : " << ckpt.iter << " / " << total << " (" << pct << "%)\n"
                  << "  limb_bits  : " << ckpt.b << "\n"
                  << "  limbs (L)  : " << ckpt.L << "\n"
                  << "  ntt_len (N): " << ckpt.N << "\n"
                  << "  residue_hex: " << to_hex16(low64) << "\n";
    }
    return 0;
}

} // namespace llv
