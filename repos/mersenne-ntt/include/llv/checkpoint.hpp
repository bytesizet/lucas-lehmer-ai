#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace llv {

struct CheckpointData {
    uint64_t p = 0;
    uint64_t iter = 0;
    uint32_t b = 0;
    uint64_t L = 0;
    uint64_t N = 0;
    std::vector<uint64_t> limbs;
};

/// Compute CRC-64/XZ (ECMA-182 reflected, init=0xFFFFFFFFFFFFFFFF, xorout=0xFFFFFFFFFFFFFFFF).
uint64_t crc64_xz(const void* data, size_t len, uint64_t init_crc = 0) noexcept;

/// Write checkpoint atomically to slot (.tmp -> fsync/FlushFileBuffers -> atomic rename).
/// Throws std::runtime_error on I/O failure.
void write_checkpoint(const std::filesystem::path& path, const CheckpointData& ckpt);

/// Read and validate checkpoint (magic, version, CRC-64/XZ, parameter consistency).
/// Throws std::runtime_error on I/O or validation failure.
CheckpointData read_checkpoint(const std::filesystem::path& path);

/// Return path to slot 'a' or 'b': <dir>/<p>.ckpt.a or <dir>/<p>.ckpt.b.
std::filesystem::path checkpoint_slot_path(const std::filesystem::path& dir, uint64_t p, int slot);

} // namespace llv
