#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace llv {

struct RunOptions {
    unsigned threads = 0; // 0 = hardware_concurrency
    std::optional<uint32_t> limb_bits;
    std::filesystem::path checkpoint_dir = ".";
    uint64_t checkpoint_every_sec = 600;
    uint64_t check_every_iters = 20000;
    bool json = false;
};

struct RunResult {
    uint64_t p = 0;
    bool is_prime = false;
    uint64_t iterations = 0;
    std::string residue_hex = "0000000000000000";
    double elapsed_sec = 0.0;
    uint64_t ntt_len = 0;
    uint32_t limb_bits = 0;
    int exit_code = 0;
};

/// Run `llv test <p>`.
RunResult run_test(uint64_t p, const RunOptions& opts);

/// Run `llv resume <checkpoint>`.
RunResult run_resume(const std::filesystem::path& ckpt_path, const RunOptions& opts);

/// Run `llv bench [p]`.
RunResult run_bench(uint64_t p, const RunOptions& opts);

/// Run `llv info <checkpoint>`. Returns exit code (0 on success, 2 on error).
int run_info(const std::filesystem::path& ckpt_path, bool json);

/// Format RunResult as a single-line JSON string matching the CLI schema.
std::string format_result_json(const RunResult& res);

} // namespace llv
