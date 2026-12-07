#include "llv/runner.hpp"

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void print_usage() {
    std::cout <<
        "Usage:\n"
        "  llv test <p> [OPTIONS]       Verify primality of M_p = 2^p - 1\n"
        "  llv resume <checkpoint>      Resume verification from a checkpoint file\n"
        "  llv bench [p] [OPTIONS]      Run 20 iterations (default p=100000007), print iter/s & ETA\n"
        "  llv info <checkpoint>        Inspect checkpoint metadata and exit\n\n"
        "Options:\n"
        "  --threads <n>                Worker thread count (default: hardware concurrency)\n"
        "  --limb-bits <b>              Override base-2^b limb width\n"
        "  --checkpoint-dir <dir>       Directory for <p>.ckpt.a / <p>.ckpt.b (default: .)\n"
        "  --checkpoint-every <sec>     Checkpoint interval in seconds (default: 600, 0 disables)\n"
        "  --check-every <iters>        Gerbicz-Li error-check interval (default: 20000, 0 disables)\n"
        "  --json                       Emit final result as a single JSON object to stdout\n"
        "  -h, --help                   Show this help message\n";
}

uint64_t parse_u64(std::string_view sv, const char* name) {
    if (sv.empty()) {
        throw std::invalid_argument(std::string("Missing value for ") + name);
    }
    uint64_t val = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        throw std::invalid_argument(std::string("Invalid integer for ") + name + ": " + std::string(sv));
    }
    return val;
}

bool parse_options(int argc, char** argv, int start_idx, llv::RunOptions& opts) {
    for (int i = start_idx; i < argc; ++i) {
        std::string_view arg(argv[i]);
        auto next_val = [&](const char* flag) -> std::string_view {
            if (i + 1 >= argc) {
                throw std::invalid_argument(std::string("Missing argument after ") + flag);
            }
            return std::string_view(argv[++i]);
        };

        if (arg == "--threads") {
            uint64_t t = parse_u64(next_val("--threads"), "--threads");
            if (t == 0 || t > 4096) throw std::invalid_argument("--threads must be in 1..4096");
            opts.threads = static_cast<unsigned>(t);
        } else if (arg == "--limb-bits") {
            uint64_t b = parse_u64(next_val("--limb-bits"), "--limb-bits");
            if (b < 8 || b > 24) throw std::invalid_argument("--limb-bits must be in 8..24");
            opts.limb_bits = static_cast<uint32_t>(b);
        } else if (arg == "--checkpoint-dir") {
            opts.checkpoint_dir = std::string(next_val("--checkpoint-dir"));
        } else if (arg == "--checkpoint-every") {
            opts.checkpoint_every_sec = parse_u64(next_val("--checkpoint-every"), "--checkpoint-every");
        } else if (arg == "--check-every") {
            opts.check_every_iters = parse_u64(next_val("--check-every"), "--check-every");
        } else if (arg == "--json") {
            opts.json = true;
        } else if (arg == "-h" || arg == "--help") {
            print_usage();
            return false;
        } else {
            throw std::invalid_argument("Unknown option: " + std::string(arg));
        }
    }
    return true;
}

void emit_result(const llv::RunResult& res, const llv::RunOptions& opts) {
    if (opts.json) {
        std::cout << llv::format_result_json(res) << "\n";
    } else if (res.exit_code != 2) {
        if (res.iterations == 0 && !res.is_prime) {
            std::cout << "M_" << res.p << " is composite (exponent p=" << res.p << " is composite)\n";
        } else {
            std::cout << "M_" << res.p << " is " << (res.is_prime ? "PRIME" : "composite")
                      << " | iters=" << res.iterations
                      << " | residue=" << res.residue_hex
                      << " | elapsed=" << res.elapsed_sec << "s\n";
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    std::string_view cmd(argv[1]);
    if (cmd == "-h" || cmd == "--help") {
        print_usage();
        return 0;
    }

    try {
        llv::RunOptions opts;
        if (cmd == "test") {
            if (argc < 3) {
                throw std::invalid_argument("llv test requires <p>");
            }
            uint64_t p = parse_u64(argv[2], "<p>");
            if (!parse_options(argc, argv, 3, opts)) return 0;
            auto res = llv::run_test(p, opts);
            emit_result(res, opts);
            return res.exit_code;
        } else if (cmd == "resume") {
            if (argc < 3) {
                throw std::invalid_argument("llv resume requires <checkpoint>");
            }
            std::filesystem::path ckpt(argv[2]);
            if (!parse_options(argc, argv, 3, opts)) return 0;
            auto res = llv::run_resume(ckpt, opts);
            emit_result(res, opts);
            return res.exit_code;
        } else if (cmd == "bench") {
            uint64_t p = 100000007ULL;
            int opt_start = 2;
            if (argc >= 3 && argv[2][0] != '-') {
                p = parse_u64(argv[2], "[p]");
                opt_start = 3;
            }
            if (!parse_options(argc, argv, opt_start, opts)) return 0;
            auto res = llv::run_bench(p, opts);
            if (opts.json) {
                std::cout << llv::format_result_json(res) << "\n";
            }
            return res.exit_code;
        } else if (cmd == "info") {
            if (argc < 3) {
                throw std::invalid_argument("llv info requires <checkpoint>");
            }
            std::filesystem::path ckpt(argv[2]);
            if (!parse_options(argc, argv, 3, opts)) return 0;
            return llv::run_info(ckpt, opts.json);
        } else {
            throw std::invalid_argument("Unknown subcommand: " + std::string(cmd));
        }
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 2;
    }
}
