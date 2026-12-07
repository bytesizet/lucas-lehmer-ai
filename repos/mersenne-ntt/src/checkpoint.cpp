#include "llv/checkpoint.hpp"
#include "llv/platform.hpp"

#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>

namespace llv {

namespace {

constexpr char CKPT_MAGIC[8] = {'L', 'L', 'V', 'C', 'K', 'P', 'T', '1'};
constexpr uint32_t CKPT_VERSION = 1;

constexpr std::array<uint64_t, 256> make_crc64_table() noexcept {
    constexpr uint64_t poly = 0xC96C5795D7870F42ULL; // Reflected ECMA-182 (CRC-64/XZ)
    std::array<uint64_t, 256> table{};
    for (uint64_t i = 0; i < 256; ++i) {
        uint64_t c = i;
        for (int k = 0; k < 8; ++k) {
            if (c & 1ULL) {
                c = (c >> 1) ^ poly;
            } else {
                c >>= 1;
            }
        }
        table[i] = c;
    }
    return table;
}

constexpr auto kCrc64Table = make_crc64_table();

void append_u32_le(std::vector<uint8_t>& buf, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        buf.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFFU));
    }
}

void append_u64_le(std::vector<uint8_t>& buf, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        buf.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFFU));
    }
}

uint32_t read_u32_le(const uint8_t* p) noexcept {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        v |= static_cast<uint32_t>(p[i]) << (8 * i);
    }
    return v;
}

uint64_t read_u64_le(const uint8_t* p) noexcept {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(p[i]) << (8 * i);
    }
    return v;
}

} // namespace

uint64_t crc64_xz(const void* data, size_t len, uint64_t init_crc) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t crc = init_crc ^ 0xFFFFFFFFFFFFFFFFULL;
    for (size_t i = 0; i < len; ++i) {
        crc = kCrc64Table[(crc ^ bytes[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFFFFFFFFFULL;
}

std::filesystem::path checkpoint_slot_path(const std::filesystem::path& dir, uint64_t p, int slot) {
    std::string name = std::to_string(p) + ".ckpt." + (slot == 0 ? "a" : "b");
    return dir / name;
}

void write_checkpoint(const std::filesystem::path& path, const CheckpointData& ckpt) {
    if (ckpt.limbs.size() != ckpt.L) {
        throw std::runtime_error("Checkpoint limbs size mismatch");
    }
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }

    const size_t payload_bytes = 8 + 4 + 5 * 8 + ckpt.L * 8;
    std::vector<uint8_t> buf;
    buf.reserve(payload_bytes + 8);

    buf.insert(buf.end(), CKPT_MAGIC, CKPT_MAGIC + 8);
    append_u32_le(buf, CKPT_VERSION);
    append_u64_le(buf, ckpt.p);
    append_u64_le(buf, ckpt.iter);
    append_u64_le(buf, static_cast<uint64_t>(ckpt.b));
    append_u64_le(buf, ckpt.L);
    append_u64_le(buf, ckpt.N);
    for (uint64_t limb : ckpt.limbs) {
        append_u64_le(buf, limb);
    }

    uint64_t crc = crc64_xz(buf.data(), buf.size());
    append_u64_le(buf, crc);

    std::filesystem::path tmp_path = path;
    tmp_path += ".tmp";

    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("Failed to open temp checkpoint for writing: " + tmp_path.string());
        }
        out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        out.flush();
        if (!out) {
            throw std::runtime_error("Failed to write checkpoint data: " + tmp_path.string());
        }
    }

    flush_and_atomic_rename(tmp_path, path);
}

CheckpointData read_checkpoint(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("Failed to open checkpoint: " + path.string());
    }
    std::streamsize sz = in.tellg();
    constexpr std::streamsize kMinSize = 8 + 4 + 5 * 8 + 8;
    if (sz < kMinSize) {
        throw std::runtime_error("Checkpoint file is too small: " + path.string());
    }
    in.seekg(0, std::ios::beg);

    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) {
        throw std::runtime_error("Failed to read checkpoint: " + path.string());
    }

    if (std::memcmp(buf.data(), CKPT_MAGIC, 8) != 0) {
        throw std::runtime_error("Invalid checkpoint magic: " + path.string());
    }

    uint32_t version = read_u32_le(buf.data() + 8);
    if (version != CKPT_VERSION) {
        throw std::runtime_error("Unsupported checkpoint version: " + std::to_string(version));
    }

    uint64_t expected_crc = read_u64_le(buf.data() + buf.size() - 8);
    uint64_t actual_crc = crc64_xz(buf.data(), buf.size() - 8);
    if (expected_crc != actual_crc) {
        throw std::runtime_error("Checkpoint CRC-64 mismatch (corrupted file): " + path.string());
    }

    CheckpointData ckpt;
    ckpt.p = read_u64_le(buf.data() + 12);
    ckpt.iter = read_u64_le(buf.data() + 20);
    uint64_t b_u64 = read_u64_le(buf.data() + 28);
    ckpt.L = read_u64_le(buf.data() + 36);
    ckpt.N = read_u64_le(buf.data() + 44);

    if (b_u64 < 8 || b_u64 > 24) {
        throw std::runtime_error("Invalid limb_bits in checkpoint");
    }
    ckpt.b = static_cast<uint32_t>(b_u64);

    size_t expected_bytes = 8 + 4 + 5 * 8 + ckpt.L * 8 + 8;
    if (buf.size() != expected_bytes) {
        throw std::runtime_error("Checkpoint length mismatch");
    }

    ckpt.limbs.resize(ckpt.L);
    const uint8_t* ptr = buf.data() + 52;
    for (size_t i = 0; i < ckpt.L; ++i) {
        ckpt.limbs[i] = read_u64_le(ptr + i * 8);
    }

    return ckpt;
}

} // namespace llv
