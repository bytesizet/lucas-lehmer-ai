#include "checkpoint/checkpoint.hpp"
#include "engine/hash.hpp"

#include <cstdio>
#include <cstring>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace llv::checkpoint {

namespace {

void write_u32_le(uint8_t* dst, uint32_t v) noexcept {
    dst[0] = static_cast<uint8_t>(v & 0xFFU);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
}

void write_u64_le(uint8_t* dst, uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        dst[i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFFU);
    }
}

uint32_t read_u32_le(const uint8_t* src) noexcept {
    return static_cast<uint32_t>(src[0]) |
           (static_cast<uint32_t>(src[1]) << 8) |
           (static_cast<uint32_t>(src[2]) << 16) |
           (static_cast<uint32_t>(src[3]) << 24);
}

uint64_t read_u64_le(const uint8_t* src) noexcept {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(src[i]) << (i * 8);
    }
    return v;
}

constexpr size_t SERIALIZED_HEADER_BYTES = 4 + 4 + 8 + 8 + 4 + 8 + 8 + 32; // 76 bytes

bool sync_file(std::FILE* f) noexcept {
    if (std::fflush(f) != 0) {
        return false;
    }
#if defined(_WIN32)
    return _commit(_fileno(f)) == 0;
#else
    return fsync(fileno(f)) == 0;
#endif
}

} // namespace

std::array<uint8_t, 32> compute_checkpoint_checksum(
    const CheckpointHeader& header,
    const std::vector<uint64_t>& limbs) {
    engine::hash::Sha256 h;
    uint8_t buf[44];
    write_u32_le(buf + 0, header.magic);
    write_u32_le(buf + 4, header.version);
    write_u64_le(buf + 8, header.p);
    write_u64_le(buf + 16, header.iteration);
    write_u32_le(buf + 24, header.limb_bits);
    write_u64_le(buf + 28, header.ntt_len);
    write_u64_le(buf + 36, header.limb_count);
    h.update(buf, sizeof(buf));

    for (uint64_t limb : limbs) {
        h.update_u64_le(limb);
    }
    return h.finalize();
}

CheckpointWriteResult write_checkpoint_atomic(
    const std::filesystem::path& target_path,
    const preflight::NttParams& params,
    uint64_t iteration,
    const std::vector<uint64_t>& limbs) {
    CheckpointWriteResult res;
    if (limbs.size() != params.L) {
        res.error = "Limb count mismatch while writing checkpoint";
        return res;
    }

    std::error_code ec;
    if (target_path.has_parent_path()) {
        std::filesystem::create_directories(target_path.parent_path(), ec);
        if (ec) {
            res.error = "Failed to create checkpoint directory: " + ec.message();
            return res;
        }
    }

    CheckpointHeader hdr;
    hdr.magic = CHECKPOINT_MAGIC;
    hdr.version = CHECKPOINT_VERSION;
    hdr.p = params.p;
    hdr.iteration = iteration;
    hdr.limb_bits = params.limb_bits;
    hdr.ntt_len = params.N;
    hdr.limb_count = params.L;
    hdr.checksum = compute_checkpoint_checksum(hdr, limbs);

    std::filesystem::path tmp_path = target_path;
    tmp_path += ".tmp";

    std::FILE* f = std::fopen(tmp_path.string().c_str(), "wb");
    if (!f) {
        res.error = "Failed to open temporary checkpoint file: " + tmp_path.string();
        return res;
    }

    uint8_t hdr_buf[SERIALIZED_HEADER_BYTES];
    write_u32_le(hdr_buf + 0, hdr.magic);
    write_u32_le(hdr_buf + 4, hdr.version);
    write_u64_le(hdr_buf + 8, hdr.p);
    write_u64_le(hdr_buf + 16, hdr.iteration);
    write_u32_le(hdr_buf + 24, hdr.limb_bits);
    write_u64_le(hdr_buf + 28, hdr.ntt_len);
    write_u64_le(hdr_buf + 36, hdr.limb_count);
    std::memcpy(hdr_buf + 44, hdr.checksum.data(), 32);

    bool write_ok = (std::fwrite(hdr_buf, 1, sizeof(hdr_buf), f) == sizeof(hdr_buf));
    if (write_ok) {
        std::vector<uint8_t> payload(limbs.size() * 8);
        for (size_t i = 0; i < limbs.size(); ++i) {
            write_u64_le(payload.data() + i * 8, limbs[i]);
        }
        if (!payload.empty()) {
            write_ok = (std::fwrite(payload.data(), 1, payload.size(), f) == payload.size());
        }
    }

    if (write_ok) {
        write_ok = sync_file(f);
    }
    std::fclose(f);

    if (!write_ok) {
        std::filesystem::remove(tmp_path, ec);
        res.error = "Failed writing/syncing temporary checkpoint file";
        return res;
    }

    std::filesystem::rename(tmp_path, target_path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        res.error = "Atomic rename failed: " + ec.message();
        return res;
    }

    res.ok = true;
    res.written_path = target_path;
    return res;
}

CheckpointReadResult read_checkpoint(const std::filesystem::path& path) {
    CheckpointReadResult res;
    std::FILE* f = std::fopen(path.string().c_str(), "rb");
    if (!f) {
        res.error = "Cannot open checkpoint file: " + path.string();
        return res;
    }

    uint8_t hdr_buf[SERIALIZED_HEADER_BYTES];
    if (std::fread(hdr_buf, 1, sizeof(hdr_buf), f) != sizeof(hdr_buf)) {
        std::fclose(f);
        res.error = "Truncated checkpoint header: " + path.string();
        return res;
    }

    CheckpointHeader hdr;
    hdr.magic = read_u32_le(hdr_buf + 0);
    hdr.version = read_u32_le(hdr_buf + 4);
    hdr.p = read_u64_le(hdr_buf + 8);
    hdr.iteration = read_u64_le(hdr_buf + 16);
    hdr.limb_bits = read_u32_le(hdr_buf + 24);
    hdr.ntt_len = read_u64_le(hdr_buf + 28);
    hdr.limb_count = read_u64_le(hdr_buf + 36);
    std::memcpy(hdr.checksum.data(), hdr_buf + 44, 32);

    if (hdr.magic != CHECKPOINT_MAGIC) {
        std::fclose(f);
        res.error = "Invalid checkpoint magic";
        return res;
    }
    if (hdr.version != CHECKPOINT_VERSION) {
        std::fclose(f);
        res.error = "Unsupported checkpoint version: " + std::to_string(hdr.version);
        return res;
    }
    if (hdr.limb_count == 0 || hdr.limb_count > (1ULL << 31)) {
        std::fclose(f);
        res.error = "Invalid checkpoint limb count";
        return res;
    }

    std::vector<uint8_t> payload(static_cast<size_t>(hdr.limb_count) * 8);
    if (std::fread(payload.data(), 1, payload.size(), f) != payload.size()) {
        std::fclose(f);
        res.error = "Truncated checkpoint payload";
        return res;
    }

    // Ensure no trailing garbage bytes
    uint8_t extra = 0;
    if (std::fread(&extra, 1, 1, f) != 0) {
        std::fclose(f);
        res.error = "Unexpected trailing bytes in checkpoint";
        return res;
    }
    std::fclose(f);

    std::vector<uint64_t> limbs(static_cast<size_t>(hdr.limb_count));
    for (size_t i = 0; i < limbs.size(); ++i) {
        limbs[i] = read_u64_le(payload.data() + i * 8);
    }

    const auto expected_sum = compute_checkpoint_checksum(hdr, limbs);
    if (expected_sum != hdr.checksum) {
        res.error = "Checkpoint checksum mismatch (corrupted header or payload)";
        return res;
    }

    res.ok = true;
    res.data.header = hdr;
    res.data.limbs = std::move(limbs);
    return res;
}

DualSlotCheckpointer::DualSlotCheckpointer(std::filesystem::path dir, uint64_t p)
    : dir_(std::move(dir)), p_(p) {}

std::filesystem::path DualSlotCheckpointer::slot_a_path() const {
    return dir_ / (std::to_string(p_) + ".ckpt.a");
}

std::filesystem::path DualSlotCheckpointer::slot_b_path() const {
    return dir_ / (std::to_string(p_) + ".ckpt.b");
}

std::filesystem::path DualSlotCheckpointer::next_slot_path() const {
    return (next_slot_ == 0) ? slot_a_path() : slot_b_path();
}

CheckpointWriteResult DualSlotCheckpointer::save(
    const preflight::NttParams& params,
    uint64_t iteration,
    const std::vector<uint64_t>& limbs) {
    const auto path = next_slot_path();
    auto res = write_checkpoint_atomic(path, params, iteration, limbs);
    if (res.ok) {
        next_slot_ = 1 - next_slot_;
    }
    return res;
}

CheckpointReadResult DualSlotCheckpointer::load_latest_valid() const {
    auto ra = read_checkpoint(slot_a_path());
    auto rb = read_checkpoint(slot_b_path());

    if (ra.ok && rb.ok) {
        return (ra.data.header.iteration >= rb.data.header.iteration) ? ra : rb;
    }
    if (ra.ok) {
        return ra;
    }
    if (rb.ok) {
        return rb;
    }
    CheckpointReadResult err;
    err.ok = false;
    err.error = "No valid checkpoint found in " + dir_.string();
    return err;
}

} // namespace llv::checkpoint
