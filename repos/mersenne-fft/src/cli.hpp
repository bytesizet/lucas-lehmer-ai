#pragma once

#include "preflight.hpp"
#include "thread_pool.hpp"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace llv {

enum class Command {
    Test,
    Resume,
    Bench,
    Info
};

enum class EngineKind {
    Ibdwt,
    Ref
};

struct RunConfig {
    Command cmd = Command::Test;
    uint64_t p = 0;
    std::filesystem::path ckpt_path;
    unsigned threads = 0; // 0 = auto
    uint64_t fft_len = 0; // 0 = auto
    std::filesystem::path checkpoint_dir = ".";
    uint64_t checkpoint_interval_sec = 600;
    uint64_t verify_every = 10000;
    uint64_t bench_iters = 1000;
    EngineKind engine = EngineKind::Ibdwt;
    bool json = false;
};

inline void print_usage(std::ostream& os = std::cout) {
    os << "Usage:\n"
       << "  llv test <p> [options]        Run LL test for prime exponent p > 2\n"
       << "  llv resume <ckpt_path> [opts] Resume an interrupted run from a checkpoint\n"
       << "  llv bench [p] [options]       Benchmark throughput & roundoff (default p=100000007)\n"
       << "  llv info <ckpt_path>          Inspect checkpoint metadata and exit\n\n"
       << "Options:\n"
       << "  --threads <n>                 Worker count (default: physical cores)\n"
       << "  --fft-len <N>                 Override transform length N (power of 2)\n"
       << "  --checkpoint-dir <dir>        Directory for checkpoints (default: .)\n"
       << "  --checkpoint-interval <sec>   Seconds between checkpoints (default: 600)\n"
       << "  --verify-every <iters>        Roundoff check cadence (default: 10000)\n"
       << "  --iters <n>                   Iteration count for bench (default: 1000)\n"
       << "  --engine <ibdwt|ref>          Backend (default: ibdwt; ref rejected if p > 100000)\n"
       << "  --json                        Emit final result as JSON to stdout\n";
}

inline uint64_t parse_u64(std::string_view s, std::string_view name) {
    if (s.empty() || s[0] == '-') {
        throw std::invalid_argument("Invalid unsigned integer for " + std::string(name));
    }
    uint64_t val = 0;
    for (char c : s) {
        if (c < '0' || c > '9') {
            throw std::invalid_argument("Invalid unsigned integer for " + std::string(name));
        }
        uint64_t next = val * 10 + static_cast<uint64_t>(c - '0');
        if (next < val) {
            throw std::invalid_argument("Overflow parsing " + std::string(name));
        }
        val = next;
    }
    return val;
}

inline RunConfig parse_cli(int argc, char** argv) {
    if (argc < 2) {
        throw std::invalid_argument("Missing subcommand");
    }

    RunConfig cfg;
    std::string_view sub = argv[1];
    int i = 2;

    if (sub == "test") {
        cfg.cmd = Command::Test;
        if (i >= argc || argv[i][0] == '-') {
            throw std::invalid_argument("Missing exponent <p> for test");
        }
        cfg.p = parse_u64(argv[i++], "p");
    } else if (sub == "resume") {
        cfg.cmd = Command::Resume;
        if (i >= argc || argv[i][0] == '-') {
            throw std::invalid_argument("Missing <ckpt_path> for resume");
        }
        cfg.ckpt_path = argv[i++];
    } else if (sub == "bench") {
        cfg.cmd = Command::Bench;
        cfg.p = 100000007ULL;
        if (i < argc && argv[i][0] != '-') {
            cfg.p = parse_u64(argv[i++], "p");
        }
    } else if (sub == "info") {
        cfg.cmd = Command::Info;
        if (i >= argc || argv[i][0] == '-') {
            throw std::invalid_argument("Missing <ckpt_path> for info");
        }
        cfg.ckpt_path = argv[i++];
    } else if (sub == "-h" || sub == "--help") {
        print_usage(std::cout);
        std::exit(0);
    } else {
        throw std::invalid_argument("Unknown subcommand: " + std::string(sub));
    }

    auto need_val = [&](std::string_view flag) -> std::string_view {
        if (i + 1 >= argc) {
            throw std::invalid_argument("Missing value for " + std::string(flag));
        }
        return argv[++i];
    };

    for (; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--threads") {
            uint64_t t = parse_u64(need_val(arg), "threads");
            if (t == 0 || t > 4096) throw std::invalid_argument("Invalid --threads");
            cfg.threads = static_cast<unsigned>(t);
        } else if (arg == "--fft-len") {
            cfg.fft_len = parse_u64(need_val(arg), "fft-len");
            if (cfg.fft_len < 16 || !is_power_of_two(cfg.fft_len)) {
                throw std::invalid_argument("--fft-len must be a power of 2 >= 16");
            }
        } else if (arg == "--checkpoint-dir") {
            cfg.checkpoint_dir = std::string(need_val(arg));
        } else if (arg == "--checkpoint-interval") {
            cfg.checkpoint_interval_sec = parse_u64(need_val(arg), "checkpoint-interval");
        } else if (arg == "--verify-every") {
            cfg.verify_every = parse_u64(need_val(arg), "verify-every");
            if (cfg.verify_every == 0) cfg.verify_every = 1;
        } else if (arg == "--iters") {
            cfg.bench_iters = parse_u64(need_val(arg), "iters");
            if (cfg.bench_iters == 0) throw std::invalid_argument("--iters must be > 0");
        } else if (arg == "--engine") {
            auto val = need_val(arg);
            if (val == "ibdwt") {
                cfg.engine = EngineKind::Ibdwt;
            } else if (val == "ref") {
                cfg.engine = EngineKind::Ref;
            } else {
                throw std::invalid_argument("Unknown --engine: " + std::string(val));
            }
        } else if (arg == "--json") {
            cfg.json = true;
        } else {
            throw std::invalid_argument("Unknown option: " + std::string(arg));
        }
    }

    if (cfg.threads == 0) {
        cfg.threads = detect_physical_cores();
    }

    return cfg;
}

} // namespace llv
