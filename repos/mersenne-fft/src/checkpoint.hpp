#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace llv {

struct CheckpointHeader {
    char magic[8];          // "LLVCKPT1"
    uint32_t version;       // 1
    uint32_t flags;         // 0
    uint64_t p;
    uint64_t iteration;
    uint64_t fft_len;
    double max_roundoff;
    uint64_t payload_bytes; // N * 8
    uint64_t checksum;      // XXH64 over bytes [0..55] + payload
};
static_assert(sizeof(CheckpointHeader) == 64, "CheckpointHeader must be 64 bytes");

struct CheckpointData {
    CheckpointHeader header{};
    std::vector<std::byte> payload;
};

namespace detail {

inline uint64_t rotl64(uint64_t x, int r) noexcept {
    return (x << r) | (x >> (64 - r));
}

inline uint64_t read_le64(const std::byte* p) noexcept {
    uint64_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline uint32_t read_le32(const std::byte* p) noexcept {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline uint64_t xxh64_round(uint64_t acc, uint64_t input) noexcept {
    constexpr uint64_t kPrime2 = 14029467366897019727ULL;
    constexpr uint64_t kPrime1 = 11400714785074694791ULL;
    acc += input * kPrime2;
    acc = rotl64(acc, 31);
    acc *= kPrime1;
    return acc;
}

inline uint64_t xxh64_merge_round(uint64_t acc, uint64_t val) noexcept {
    constexpr uint64_t kPrime1 = 11400714785074694791ULL;
    constexpr uint64_t kPrime4 = 9650029242287828579ULL;
    val = xxh64_round(0, val);
    acc ^= val;
    acc = acc * kPrime1 + kPrime4;
    return acc;
}

class Xxh64 {
public:
    explicit Xxh64(uint64_t seed = 0) noexcept { reset(seed); }

    void reset(uint64_t seed = 0) noexcept {
        constexpr uint64_t kPrime1 = 11400714785074694791ULL;
        constexpr uint64_t kPrime2 = 14029467366897019727ULL;
        seed_ = seed;
        v1_ = seed + kPrime1 + kPrime2;
        v2_ = seed + kPrime2;
        v3_ = seed;
        v4_ = seed - kPrime1;
        total_len_ = 0;
        mem_size_ = 0;
    }

    void update(std::span<const std::byte> data) noexcept {
        const std::byte* p = data.data();
        size_t len = data.size();
        total_len_ += len;

        if (mem_size_ + len < 32) {
            std::memcpy(mem_ + mem_size_, p, len);
            mem_size_ += len;
            return;
        }

        if (mem_size_ > 0) {
            size_t fill = 32 - mem_size_;
            std::memcpy(mem_ + mem_size_, p, fill);
            v1_ = xxh64_round(v1_, read_le64(mem_ + 0));
            v2_ = xxh64_round(v2_, read_le64(mem_ + 8));
            v3_ = xxh64_round(v3_, read_le64(mem_ + 16));
            v4_ = xxh64_round(v4_, read_le64(mem_ + 24));
            p += fill;
            len -= fill;
            mem_size_ = 0;
        }

        while (len >= 32) {
            v1_ = xxh64_round(v1_, read_le64(p + 0));
            v2_ = xxh64_round(v2_, read_le64(p + 8));
            v3_ = xxh64_round(v3_, read_le64(p + 16));
            v4_ = xxh64_round(v4_, read_le64(p + 24));
            p += 32;
            len -= 32;
        }

        if (len > 0) {
            std::memcpy(mem_, p, len);
            mem_size_ = len;
        }
    }

    uint64_t digest() const noexcept {
        constexpr uint64_t kPrime1 = 11400714785074694791ULL;
        constexpr uint64_t kPrime2 = 14029467366897019727ULL;
        constexpr uint64_t kPrime3 = 1609587929392839161ULL;
        constexpr uint64_t kPrime4 = 9650029242287828579ULL;
        constexpr uint64_t kPrime5 = 2870177450012600261ULL;

        uint64_t h = 0;
        if (total_len_ >= 32) {
            h = rotl64(v1_, 1) + rotl64(v2_, 7) + rotl64(v3_, 12) + rotl64(v4_, 18);
            h = xxh64_merge_round(h, v1_);
            h = xxh64_merge_round(h, v2_);
            h = xxh64_merge_round(h, v3_);
            h = xxh64_merge_round(h, v4_);
        } else {
            h = seed_ + kPrime5;
        }
        h += total_len_;

        const std::byte* p = mem_;
        size_t len = mem_size_;
        while (len >= 8) {
            uint64_t k1 = xxh64_round(0, read_le64(p));
            h ^= k1;
            h = rotl64(h, 27) * kPrime1 + kPrime4;
            p += 8;
            len -= 8;
        }
        if (len >= 4) {
            h ^= static_cast<uint64_t>(read_le32(p)) * kPrime1;
            h = rotl64(h, 23) * kPrime2 + kPrime3;
            p += 4;
            len -= 4;
        }
        while (len > 0) {
            h ^= static_cast<uint64_t>(std::to_integer<uint8_t>(*p)) * kPrime5;
            h = rotl64(h, 11) * kPrime1;
            ++p;
            --len;
        }

        h ^= h >> 33;
        h *= kPrime2;
        h ^= h >> 29;
        h *= kPrime3;
        h ^= h >> 32;
        return h;
    }

private:
    uint64_t seed_ = 0;
    uint64_t v1_ = 0, v2_ = 0, v3_ = 0, v4_ = 0;
    uint64_t total_len_ = 0;
    std::byte mem_[32]{};
    size_t mem_size_ = 0;
};

} // namespace detail

inline uint64_t compute_checkpoint_checksum(const CheckpointHeader& hdr,
                                            std::span<const std::byte> payload) noexcept {
    detail::Xxh64 hasher;
    hasher.update(std::span<const std::byte>(
        reinterpret_cast<const std::byte*>(&hdr), 56));
    hasher.update(payload);
    return hasher.digest();
}

inline std::filesystem::path checkpoint_slot_path(const std::filesystem::path& dir,
                                                  uint64_t p,
                                                  bool slot_b) {
    return dir / ("M" + std::to_string(p) + (slot_b ? ".ckpt.b" : ".ckpt.a"));
}

inline void write_checkpoint(const std::filesystem::path& path,
                             uint64_t p,
                             uint64_t iteration,
                             uint64_t fft_len,
                             double max_roundoff,
                             std::span<const std::byte> state) {
    CheckpointHeader hdr{};
    std::memcpy(hdr.magic, "LLVCKPT1", 8);
    hdr.version = 1;
    hdr.flags = 0;
    hdr.p = p;
    hdr.iteration = iteration;
    hdr.fft_len = fft_len;
    hdr.max_roundoff = max_roundoff;
    hdr.payload_bytes = static_cast<uint64_t>(state.size());
    hdr.checksum = compute_checkpoint_checksum(hdr, state);

    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::filesystem::path tmp_path = path;
    tmp_path += ".tmp";

#if defined(_WIN32)
    FILE* f = _wfopen(tmp_path.c_str(), L"wb");
#else
    FILE* f = std::fopen(tmp_path.c_str(), "wb");
#endif
    if (!f) {
        throw std::runtime_error("Failed to open checkpoint temp file: " + tmp_path.string());
    }

    bool ok = std::fwrite(&hdr, sizeof(hdr), 1, f) == 1;
    if (ok && !state.empty()) {
        ok = std::fwrite(state.data(), 1, state.size(), f) == state.size();
    }
    if (ok) {
        ok = (std::fflush(f) == 0);
    }
    if (ok) {
#if defined(_WIN32)
        ok = (_commit(_fileno(f)) == 0);
#else
        ok = (fsync(fileno(f)) == 0);
#endif
    }
    std::fclose(f);

    if (!ok) {
        std::filesystem::remove(tmp_path, ec);
        throw std::runtime_error("Failed to write checkpoint file: " + tmp_path.string());
    }

    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        throw std::runtime_error("Failed to rename checkpoint file: " + path.string());
    }
}

inline CheckpointData read_checkpoint_file(const std::filesystem::path& path) {
#if defined(_WIN32)
    FILE* f = _wfopen(path.c_str(), L"rb");
#else
    FILE* f = std::fopen(path.c_str(), "rb");
#endif
    if (!f) {
        throw std::runtime_error("Cannot open checkpoint: " + path.string());
    }

    CheckpointData data;
    if (std::fread(&data.header, sizeof(data.header), 1, f) != 1) {
        std::fclose(f);
        throw std::runtime_error("Truncated checkpoint header: " + path.string());
    }

    if (std::memcmp(data.header.magic, "LLVCKPT1", 8) != 0) {
        std::fclose(f);
        throw std::runtime_error("Invalid checkpoint magic: " + path.string());
    }
    if (data.header.version != 1) {
        std::fclose(f);
        throw std::runtime_error("Unsupported checkpoint version: " + path.string());
    }
    if (data.header.fft_len == 0 ||
        data.header.payload_bytes != data.header.fft_len * sizeof(double)) {
        std::fclose(f);
        throw std::runtime_error("Invalid checkpoint payload size: " + path.string());
    }

    data.payload.resize(static_cast<size_t>(data.header.payload_bytes));
    if (std::fread(data.payload.data(), 1, data.payload.size(), f) != data.payload.size()) {
        std::fclose(f);
        throw std::runtime_error("Truncated checkpoint payload: " + path.string());
    }
    // Check for trailing bytes
    uint8_t extra = 0;
    if (std::fread(&extra, 1, 1, f) != 0) {
        std::fclose(f);
        throw std::runtime_error("Unexpected trailing data in checkpoint: " + path.string());
    }
    std::fclose(f);

    uint64_t actual_sum = compute_checkpoint_checksum(data.header, data.payload);
    if (actual_sum != data.header.checksum) {
        throw std::runtime_error("Checkpoint checksum mismatch: " + path.string());
    }
    return data;
}

inline CheckpointData load_checkpoint_auto(const std::filesystem::path& target,
                                           std::filesystem::path* resolved_path = nullptr) {
    namespace fs = std::filesystem;
    std::error_code ec;

    if (fs::is_directory(target, ec)) {
        std::vector<fs::path> candidates;
        for (const auto& entry : fs::directory_iterator(target, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            auto name = entry.path().filename().string();
            if (name.rfind(".ckpt.a") != std::string::npos ||
                name.rfind(".ckpt.b") != std::string::npos) {
                candidates.push_back(entry.path());
            }
        }
        bool found = false;
        CheckpointData best;
        fs::path best_path;
        for (const auto& c : candidates) {
            try {
                auto d = read_checkpoint_file(c);
                if (!found || d.header.iteration > best.header.iteration) {
                    best = std::move(d);
                    best_path = c;
                    found = true;
                }
            } catch (...) {
                // Skip corrupt slot
            }
        }
        if (!found) {
            throw std::runtime_error("No valid checkpoint found in directory: " + target.string());
        }
        if (resolved_path) *resolved_path = best_path;
        return best;
    }

    if (fs::is_regular_file(target, ec)) {
        auto d = read_checkpoint_file(target);
        if (resolved_path) *resolved_path = target;
        return d;
    }

    // Try <target>.a and <target>.b if a base path was given
    fs::path pa = target; pa += ".a";
    fs::path pb = target; pb += ".b";
    bool found = false;
    CheckpointData best;
    fs::path best_path;
    for (const auto& c : {pa, pb}) {
        if (!fs::is_regular_file(c, ec)) continue;
        try {
            auto d = read_checkpoint_file(c);
            if (!found || d.header.iteration > best.header.iteration) {
                best = std::move(d);
                best_path = c;
                found = true;
            }
        } catch (...) {
        }
    }
    if (found) {
        if (resolved_path) *resolved_path = best_path;
        return best;
    }

    throw std::runtime_error("Checkpoint not found: " + target.string());
}

} // namespace llv
