#pragma once

#include "preflight/preflight.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace llv::checkpoint {

inline constexpr uint32_t CHECKPOINT_MAGIC = 0x43564C4C; // "LLVC"
inline constexpr uint32_t CHECKPOINT_VERSION = 1;

struct CheckpointHeader {
    uint32_t magic = CHECKPOINT_MAGIC;
    uint32_t version = CHECKPOINT_VERSION;
    uint64_t p = 0;
    uint64_t iteration = 0;
    uint32_t limb_bits = 0;
    uint64_t ntt_len = 0;
    uint64_t limb_count = 0;
    std::array<uint8_t, 32> checksum{};
};

struct CheckpointData {
    CheckpointHeader header;
    std::vector<uint64_t> limbs;
};

struct CheckpointReadResult {
    bool ok = false;
    std::string error;
    CheckpointData data;
};

struct CheckpointWriteResult {
    bool ok = false;
    std::string error;
    std::filesystem::path written_path;
};

/// Compute SHA-256 checksum over header fields (excluding checksum) and limbs.
std::array<uint8_t, 32> compute_checkpoint_checksum(
    const CheckpointHeader& header,
    const std::vector<uint64_t>& limbs);

/// Atomically write a checkpoint file via temp file, flush/fsync, and rename.
CheckpointWriteResult write_checkpoint_atomic(
    const std::filesystem::path& target_path,
    const preflight::NttParams& params,
    uint64_t iteration,
    const std::vector<uint64_t>& limbs);

/// Read and verify a checkpoint file (magic, version, bounds, and SHA-256 checksum).
CheckpointReadResult read_checkpoint(const std::filesystem::path& path);

/// Dual-slot (<p>.ckpt.a / <p>.ckpt.b) rotating atomic checkpointer.
class DualSlotCheckpointer {
public:
    DualSlotCheckpointer(std::filesystem::path dir, uint64_t p);

    std::filesystem::path slot_a_path() const;
    std::filesystem::path slot_b_path() const;
    std::filesystem::path next_slot_path() const;

    CheckpointWriteResult save(
        const preflight::NttParams& params,
        uint64_t iteration,
        const std::vector<uint64_t>& limbs);

    /// Find the newest valid checkpoint between slot A and slot B.
    CheckpointReadResult load_latest_valid() const;

private:
    std::filesystem::path dir_;
    uint64_t p_;
    int next_slot_ = 0; // 0 = a, 1 = b
};

} // namespace llv::checkpoint
