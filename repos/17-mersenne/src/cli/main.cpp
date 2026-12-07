#include "checkpoint/checkpoint.hpp"
#include "engine/avx_ntt_backend.hpp"
#include "engine/gmp_backend.hpp"
#include "engine/hash.hpp"
#include "engine/proth_ntt_backend.hpp"
#include "engine/scalar_ntt_backend.hpp"
#include "engine/squaring_engine.hpp"
#include "integrity/gerbicz_li.hpp"
#include "preflight/preflight.hpp"

#include <atomic>
#include <bit>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

volatile std::sig_atomic_t g_stop_requested = 0;

void handle_signal(int /*sig*/) {
    g_stop_requested = 1;
}

#if defined(_WIN32)
BOOL WINAPI handle_console_ctrl(DWORD ctrl_type) {
    switch (ctrl_type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
        g_stop_requested = 1;
        return TRUE;
    default:
        return FALSE;
    }
}
#endif

void install_signal_handlers() {
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);
#if defined(_WIN32)
    SetConsoleCtrlHandler(handle_console_ctrl, TRUE);
#endif
}

std::string hex_u64(uint64_t v) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::setw(16) << std::setfill('0') << v;
    return oss.str();
}

std::string hex_256(const std::array<uint8_t, 32>& h) {
    std::ostringstream oss;
    for (uint8_t b : h) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(b);
    }
    return oss.str();
}

std::string format_duration(double seconds) {
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    const uint64_t total = static_cast<uint64_t>(seconds);
    const uint64_t d = total / 86400;
    const uint64_t h = (total % 86400) / 3600;
    const uint64_t m = (total % 3600) / 60;
    const uint64_t s = total % 60;
    std::ostringstream oss;
    if (d > 0) oss << d << "d ";
    if (h > 0 || d > 0) oss << h << "h ";
    if (m > 0 || h > 0 || d > 0) oss << m << "m ";
    oss << std::fixed << std::setprecision(seconds < 60.0 ? 2 : 0)
        << (seconds < 60.0 ? seconds : static_cast<double>(s)) << "s";
    return oss.str();
}

struct CliOptions {
    std::string subcommand;
    std::string target;
    size_t threads = std::max<size_t>(1, std::thread::hardware_concurrency());
    std::filesystem::path checkpoint_dir = ".";
    uint64_t checkpoint_interval = 50000;
    uint64_t check_interval = 20000;
    uint64_t bench_iterations = 0;
    llv::preflight::FieldType field = llv::preflight::FieldType::Goldilocks;
    llv::preflight::MatrixMode matrix_mode = llv::preflight::MatrixMode::TwoD;
    bool json = false;
    bool scalar = false;
    bool gmp = false;
    size_t karatsuba_levels = 0;
};

void print_usage() {
    std::cerr
        << "Usage:\n"
        << "  llv test <p> [options]\n"
        << "  llv resume <checkpoint> [options]\n"
        << "  llv bench [p] [options]\n"
        << "  llv info <checkpoint> [--json]\n\n"
        << "Options:\n"
        << "  --threads <n>               Number of CPU worker threads (default: hardware concurrency)\n"
        << "  --checkpoint-dir <dir>      Directory for dual-slot checkpoints (default: .)\n"
        << "  --checkpoint-interval <n>   Iterations between checkpoints (default: 50000, 0 disables)\n"
        << "  --check-interval <n>        Iterations between Gerbicz-Li checks (default: 20000, 0 disables)\n"
        << "  --iterations <n>            Iteration count for 'bench'\n"
        << "  --field <goldilocks|proth448|proth832> NTT field backend (default: goldilocks)\n"
        << "  --matrix-mode <2d|1d>       NTT matrix layout mode (default: 2d)\n"
        << "  --scalar                    Use portable scalar NTT backend\n"
        << "  --gmp                       Use GMP arbitrary-precision squaring backend\n"
        << "  --karatsuba-levels <n>      Karatsuba parallel decomposition levels for GMP (default: 0)\n"
        << "  --json                      Emit structured JSON output on stdout\n"
        << "  -h, --help                  Show this help message\n";
}

bool parse_u64(const std::string& s, uint64_t& out) {
    if (s.empty()) return false;
    try {
        size_t pos = 0;
        unsigned long long val = std::stoull(s, &pos, 10);
        if (pos != s.size()) return false;
        out = static_cast<uint64_t>(val);
        return true;
    } catch (...) {
        return false;
    }
}

std::unique_ptr<llv::engine::SquaringEngine> make_engine(
    const llv::preflight::NttParams& params,
    const CliOptions& opts) {
    if (opts.gmp) {
        return std::make_unique<llv::engine::GmpBackend>(params, opts.karatsuba_levels);
    }
    if (params.field == llv::preflight::FieldType::Proth448) {
        return std::make_unique<llv::engine::Proth448NttBackend>(params, opts.threads);
    }
    if (params.field == llv::preflight::FieldType::Proth832) {
        return std::make_unique<llv::engine::Proth832NttBackend>(params, opts.threads);
    }
    if (opts.scalar) {
        return std::make_unique<llv::engine::ScalarNttBackend>(params);
    }
    return std::make_unique<llv::engine::AvxNttBackend>(params, opts.threads, true);
}

int run_ll_loop(
    const llv::preflight::NttParams& params,
    std::unique_ptr<llv::engine::SquaringEngine> engine,
    uint64_t start_iter,
    const CliOptions& opts) {
    const uint64_t total_iters = params.p - 2;
    llv::checkpoint::DualSlotCheckpointer ckpt(opts.checkpoint_dir, params.p);
    llv::integrity::GerbiczLiChecker checker(opts.check_interval);

    if (opts.check_interval > 0) {
        checker.record_verified(start_iter, engine->get_limbs());
    }

    const auto t_start = std::chrono::steady_clock::now();
    auto t_last_report = t_start;
    uint64_t iter = start_iter;

    while (iter < total_iters) {
        engine->step();
        ++iter;

        if (opts.check_interval > 0 && (iter % opts.check_interval == 0)) {
            auto chk = checker.verify_and_recover(*engine, iter, opts.threads);
            if (!chk.ok) {
                std::cerr << "[INTEGRITY] " << chk.message << "\n";
                if (!chk.rolled_back) {
                    return 2;
                }
                iter = chk.rollback_iteration;
                continue;
            }
        }

        if (opts.checkpoint_interval > 0 && (iter % opts.checkpoint_interval == 0)) {
            auto wr = ckpt.save(params, iter, engine->get_limbs());
            if (!wr.ok) {
                std::cerr << "[CHECKPOINT] Warning: " << wr.error << "\n";
            }
        }

        if (g_stop_requested) {
            auto wr = ckpt.save(params, iter, engine->get_limbs());
            if (!wr.ok) {
                std::cerr << "Interrupted at iteration " << iter
                          << "; failed to write checkpoint: " << wr.error << "\n";
                return 2;
            }
            if (opts.json) {
                std::cout << "{"
                          << "\"exponent\":" << params.p << ","
                          << "\"status\":\"interrupted\","
                          << "\"iteration\":" << iter << ","
                          << "\"total_iterations\":" << total_iters << ","
                          << "\"checkpoint\":\"" << wr.written_path.generic_string() << "\""
                          << "}\n";
            } else {
                std::cerr << "\nInterrupted at iteration " << iter << "/" << total_iters
                          << ". Checkpoint saved to " << wr.written_path.string() << "\n";
            }
            return 2;
        }

        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<double>(now - t_last_report).count() >= 1.0) {
            const double elapsed = std::chrono::duration<double>(now - t_start).count();
            const uint64_t done_since_start = iter - start_iter;
            const double rate = (elapsed > 0.0) ? (static_cast<double>(done_since_start) / elapsed) : 0.0;
            const double pct = 100.0 * static_cast<double>(iter) / static_cast<double>(total_iters);
            const double eta = (rate > 0.0) ? (static_cast<double>(total_iters - iter) / rate) : 0.0;

            std::cerr << "\r[" << std::fixed << std::setprecision(2) << pct << "%] "
                      << iter << "/" << total_iters
                      << " | " << std::setprecision(1) << rate << " it/s"
                      << " | ETA: " << format_duration(eta) << "   " << std::flush;
            t_last_report = now;
        }
    }

    const auto t_end = std::chrono::steady_clock::now();
    const double elapsed = std::chrono::duration<double>(t_end - t_start).count();
    const bool is_prime = engine->is_zero();
    const uint64_t h64 = engine->residue_hash64();
    const auto h256 = engine->residue_hash256();

    if (opts.json) {
        std::cout << "{"
                  << "\"exponent\":" << params.p << ","
                  << "\"mersenne_prime\":" << (is_prime ? "true" : "false") << ","
                  << "\"status\":\"" << (is_prime ? "prime" : "composite") << "\","
                  << "\"iterations\":" << total_iters << ","
                  << "\"elapsed_seconds\":" << std::fixed << std::setprecision(6) << elapsed << ","
                  << "\"residue_hash64\":\"" << hex_u64(h64) << "\","
                  << "\"residue_hash256\":\"" << hex_256(h256) << "\""
                  << "}\n";
    } else {
        if (start_iter < total_iters && std::chrono::duration<double>(t_end - t_start).count() >= 1.0) {
            std::cerr << "\n";
        }
        std::cout << "M_" << params.p << " = 2^" << params.p << " - 1 is "
                  << (is_prime ? "PRIME" : "COMPOSITE") << "\n"
                  << "  Iterations: " << total_iters << "\n"
                  << "  Elapsed:    " << format_duration(elapsed) << "\n"
                  << "  Hash64:     " << hex_u64(h64) << "\n"
                  << "  Hash256:    " << hex_256(h256) << "\n";
    }

    return is_prime ? 0 : 1;
}

int cmd_test(const CliOptions& opts) {
    uint64_t p = 0;
    if (!parse_u64(opts.target, p)) {
        std::cerr << "Error: invalid exponent '" << opts.target << "'\n";
        return 2;
    }
    auto pf = llv::preflight::validate_and_size(p, opts.field, opts.matrix_mode);
    if (!pf.ok) {
        std::cerr << "Error: " << pf.error << "\n";
        return 2;
    }
    auto engine = make_engine(pf.params, opts);
    engine->set_initial_four();
    return run_ll_loop(pf.params, std::move(engine), 0ULL, opts);
}

int cmd_resume(const CliOptions& opts) {
    auto rd = llv::checkpoint::read_checkpoint(opts.target);
    if (!rd.ok) {
        std::cerr << "Error: " << rd.error << "\n";
        return 2;
    }

    auto pf = llv::preflight::validate_and_size(rd.data.header.p);
    if (!pf.ok) {
        std::cerr << "Error: " << pf.error << "\n";
        return 2;
    }
    if (rd.data.header.limb_bits != pf.params.limb_bits ||
        rd.data.header.ntt_len != pf.params.N ||
        rd.data.header.limb_count != pf.params.L) {
        std::cerr << "Error: checkpoint parameters do not match preflight sizing\n";
        return 2;
    }

    auto engine = make_engine(pf.params, opts);
    engine->set_limbs(rd.data.limbs);
    return run_ll_loop(pf.params, std::move(engine), rd.data.header.iteration, opts);
}

int cmd_bench(const CliOptions& opts) {
    uint64_t p = 100000007ULL;
    if (!opts.target.empty() && !parse_u64(opts.target, p)) {
        std::cerr << "Error: invalid exponent '" << opts.target << "'\n";
        return 2;
    }
    auto pf = llv::preflight::validate_and_size(p, opts.field, opts.matrix_mode);
    if (!pf.ok) {
        std::cerr << "Error: " << pf.error << "\n";
        return 2;
    }

    uint64_t iters = opts.bench_iterations;
    if (iters == 0) {
        const bool is_large_proth =
            (pf.params.field != llv::preflight::FieldType::Goldilocks) && (pf.params.N >= (1ULL << 19));
        iters = (pf.params.N >= (1ULL << 20) || is_large_proth) ? 5ULL : 200ULL;
    }

    auto engine = make_engine(pf.params, opts);
    if (opts.gmp) {
        // Seed a full p-bit residue so GMP benchmarks steady-state p-bit squaring
        // rather than small-integer growth from s_0 = 4.
        std::vector<uint64_t> seed(static_cast<size_t>(pf.params.L));
        const uint32_t b = pf.params.limb_bits;
        const uint64_t mask_b = (b == 64) ? ~0ULL : ((1ULL << b) - 1ULL);
        uint64_t x = 0x9e3779b97f4a7c15ULL;
        for (size_t i = 0; i < seed.size(); ++i) {
            x ^= x >> 12;
            x ^= x << 25;
            x ^= x >> 27;
            seed[i] = (x * 0x2545F4914F6CDD1DULL) & mask_b;
        }
        const uint32_t r = static_cast<uint32_t>(
            pf.params.p - static_cast<uint64_t>(pf.params.L - 1) * b);
        const uint64_t mask_r = (r == 64) ? ~0ULL : ((1ULL << r) - 1ULL);
        seed.back() = (seed.back() & mask_r) | (1ULL << (r - 1));
        engine->set_limbs(seed);
    } else {
        engine->set_initial_four();
    }

    // Warmup 1 step
    engine->step();

    const auto t0 = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < iters; ++i) {
        engine->step();
    }
    const auto t1 = std::chrono::steady_clock::now();

    const double elapsed = std::chrono::duration<double>(t1 - t0).count();
    const double rate = (elapsed > 0.0) ? (static_cast<double>(iters) / elapsed) : 0.0;
    const double est_total_sec = (rate > 0.0) ? (static_cast<double>(p - 2) / rate) : 0.0;

    const char* field_name = "goldilocks";
    uint64_t w_mul = 1ULL;
    if (opts.gmp) {
        field_name = "gmp";
        w_mul = 0ULL;
    } else if (pf.params.field == llv::preflight::FieldType::Proth448) {
        field_name = "proth448";
        w_mul = 72ULL; // WORDS * (WORDS + 1) = 8 * 9
    } else if (pf.params.field == llv::preflight::FieldType::Proth832) {
        field_name = "proth832";
        w_mul = 210ULL; // WORDS * (WORDS + 1) = 14 * 15
    }

    const uint64_t log2_n = static_cast<uint64_t>(std::countr_zero(pf.params.N));
    const uint64_t field_muls = opts.gmp
        ? 0ULL
        : ((pf.params.R == 1)
            ? pf.params.N * (log2_n + 2ULL)
            : pf.params.N * (log2_n + 6ULL));
    const uint64_t field_adds = opts.gmp ? 0ULL : (2ULL * pf.params.N * log2_n);
    const uint64_t u64_muls = field_muls * w_mul;
    const char* matrix_mode_str = (pf.params.R == 1) ? "1d" : "2d";

    if (opts.json) {
        std::cout << "{"
                  << "\"exponent\":" << pf.params.p << ","
                  << "\"field\":\"" << field_name << "\","
                  << "\"matrix_mode\":\"" << matrix_mode_str << "\","
                  << "\"limb_bits\":" << pf.params.limb_bits << ","
                  << "\"L\":" << pf.params.L << ","
                  << "\"N\":" << pf.params.N << ","
                  << "\"R\":" << pf.params.R << ","
                  << "\"C\":" << pf.params.C << ","
                  << "\"threads\":" << opts.threads << ","
                  << "\"iterations\":" << iters << ","
                  << "\"elapsed_seconds\":" << std::fixed << std::setprecision(6) << elapsed << ","
                  << "\"iterations_per_sec\":" << std::setprecision(2) << rate << ","
                  << "\"estimated_run_seconds\":" << std::setprecision(2) << est_total_sec << ","
                  << "\"field_muls\":" << field_muls << ","
                  << "\"field_adds\":" << field_adds << ","
                  << "\"u64_muls\":" << u64_muls
                  << "}\n";
    } else {
        const bool is_1d = (pf.params.R == 1);
        const char* mode_label = opts.scalar ? " (scalar)" : (is_1d ? " (1d)" : " (four-step)");
        if (opts.gmp) {
            mode_label = " (gmp)";
        } else if (pf.params.field == llv::preflight::FieldType::Proth448) {
            mode_label = is_1d ? " (proth448 1d)" : " (proth448 four-step)";
        } else if (pf.params.field == llv::preflight::FieldType::Proth832) {
            mode_label = is_1d ? " (proth832 1d)" : " (proth832 four-step)";
        }
        std::cout << "Benchmark M_" << pf.params.p << ":\n"
                  << "  NTT Dimensions: N=" << pf.params.N
                  << " (" << pf.params.R << "x" << pf.params.C << "), "
                  << "b=" << pf.params.limb_bits << " bits, L=" << pf.params.L << "\n"
                  << "  Threads:        " << opts.threads << mode_label << "\n"
                  << "  Throughput:     " << std::fixed << std::setprecision(2) << rate << " it/s"
                  << " (" << iters << " iters in " << format_duration(elapsed) << ")\n"
                  << "  Ops/step:       " << field_muls << " field_muls, "
                  << field_adds << " field_adds, " << u64_muls << " u64_muls\n"
                  << "  Estimated Run:  " << format_duration(est_total_sec) << "\n";
    }
    return 0;
}

int cmd_info(const CliOptions& opts) {
    auto rd = llv::checkpoint::read_checkpoint(opts.target);
    if (!rd.ok) {
        std::cerr << "Error: " << rd.error << "\n";
        return 2;
    }

    const auto& h = rd.data.header;
    const uint64_t total_iters = (h.p > 2) ? (h.p - 2) : 1;
    const double pct = 100.0 * static_cast<double>(h.iteration) / static_cast<double>(total_iters);
    const uint64_t h64 = llv::engine::hash::fnv1a_64(rd.data.limbs);
    const auto h256 = llv::engine::hash::sha256_limbs(rd.data.limbs);

    if (opts.json) {
        std::cout << "{"
                  << "\"exponent\":" << h.p << ","
                  << "\"iteration\":" << h.iteration << ","
                  << "\"total_iterations\":" << total_iters << ","
                  << "\"completion_percent\":" << std::fixed << std::setprecision(4) << pct << ","
                  << "\"limb_bits\":" << h.limb_bits << ","
                  << "\"ntt_len\":" << h.ntt_len << ","
                  << "\"residue_hash64\":\"" << hex_u64(h64) << "\","
                  << "\"residue_hash256\":\"" << hex_256(h256) << "\""
                  << "}\n";
    } else {
        std::cout << "Checkpoint Info (" << opts.target << "):\n"
                  << "  Exponent:   M_" << h.p << "\n"
                  << "  Iteration:  " << h.iteration << " / " << total_iters
                  << " (" << std::fixed << std::setprecision(2) << pct << "%)\n"
                  << "  NTT Config: N=" << h.ntt_len << ", b=" << h.limb_bits
                  << ", L=" << h.limb_count << "\n"
                  << "  Hash64:     " << hex_u64(h64) << "\n"
                  << "  Hash256:    " << hex_256(h256) << "\n";
    }
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    install_signal_handlers();

    if (argc < 2) {
        print_usage();
        return 2;
    }

    CliOptions opts;
    std::vector<std::string> positional;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        } else if (arg == "--json") {
            opts.json = true;
        } else if (arg == "--scalar") {
            opts.scalar = true;
        } else if (arg == "--gmp") {
            opts.gmp = true;
        } else if (arg == "--karatsuba-levels") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --karatsuba-levels requires a value\n";
                return 2;
            }
            const std::string val_str = argv[++i];
            uint64_t val = 0;
            if (val_str.empty() ||
                val_str.find_first_not_of("0123456789") != std::string::npos ||
                !parse_u64(val_str, val)) {
                std::cerr << "Error: invalid --karatsuba-levels value\n";
                return 2;
            }
            opts.karatsuba_levels = static_cast<size_t>(val);
        } else if (arg == "--threads") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --threads requires a value\n";
                return 2;
            }
            uint64_t val = 0;
            if (!parse_u64(argv[++i], val) || val == 0) {
                std::cerr << "Error: invalid --threads value\n";
                return 2;
            }
            opts.threads = static_cast<size_t>(val);
        } else if (arg == "--checkpoint-dir") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --checkpoint-dir requires a value\n";
                return 2;
            }
            opts.checkpoint_dir = argv[++i];
        } else if (arg == "--checkpoint-interval") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --checkpoint-interval requires a value\n";
                return 2;
            }
            if (!parse_u64(argv[++i], opts.checkpoint_interval)) {
                std::cerr << "Error: invalid --checkpoint-interval value\n";
                return 2;
            }
        } else if (arg == "--check-interval") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --check-interval requires a value\n";
                return 2;
            }
            if (!parse_u64(argv[++i], opts.check_interval)) {
                std::cerr << "Error: invalid --check-interval value\n";
                return 2;
            }
        } else if (arg == "--iterations") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --iterations requires a value\n";
                return 2;
            }
            if (!parse_u64(argv[++i], opts.bench_iterations) || opts.bench_iterations == 0) {
                std::cerr << "Error: invalid --iterations value\n";
                return 2;
            }
        } else if (arg == "--field") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --field requires a value\n";
                return 2;
            }
            const std::string val = argv[++i];
            if (val == "goldilocks") {
                opts.field = llv::preflight::FieldType::Goldilocks;
            } else if (val == "proth448") {
                opts.field = llv::preflight::FieldType::Proth448;
            } else if (val == "proth832") {
                opts.field = llv::preflight::FieldType::Proth832;
            } else {
                std::cerr << "Error: invalid --field value '" << val
                          << "' (expected 'goldilocks', 'proth448', or 'proth832')\n";
                return 2;
            }
        } else if (arg == "--matrix-mode") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --matrix-mode requires a value\n";
                return 2;
            }
            const std::string val = argv[++i];
            if (val == "2d") {
                opts.matrix_mode = llv::preflight::MatrixMode::TwoD;
            } else if (val == "1d") {
                opts.matrix_mode = llv::preflight::MatrixMode::OneD;
            } else {
                std::cerr << "Error: invalid --matrix-mode value '" << val
                          << "' (expected '2d' or '1d')\n";
                return 2;
            }
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "Error: unknown option '" << arg << "'\n";
            return 2;
        } else {
            positional.push_back(arg);
        }
    }

    if (positional.empty()) {
        print_usage();
        return 2;
    }

    opts.subcommand = positional[0];
    if (positional.size() >= 2) {
        opts.target = positional[1];
    }

    if (opts.subcommand == "test") {
        if (opts.target.empty()) {
            std::cerr << "Error: 'test' requires <p>\n";
            return 2;
        }
        return cmd_test(opts);
    } else if (opts.subcommand == "resume") {
        if (opts.target.empty()) {
            std::cerr << "Error: 'resume' requires <checkpoint>\n";
            return 2;
        }
        return cmd_resume(opts);
    } else if (opts.subcommand == "bench") {
        return cmd_bench(opts);
    } else if (opts.subcommand == "info") {
        if (opts.target.empty()) {
            std::cerr << "Error: 'info' requires <checkpoint>\n";
            return 2;
        }
        return cmd_info(opts);
    }

    std::cerr << "Error: unknown subcommand '" << opts.subcommand << "'\n";
    return 2;
}
